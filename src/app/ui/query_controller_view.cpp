// Sort, filter and view history of a data tab: the part of QueryController that shapes the
// query of a table. Split from query_controller.cpp to keep that file maintainable.
#include "query_controller.h"
#include "query_state.h"
#include "table_edit_model.h"

#include <quarry/table_query.h>

#include <QRegularExpression>

#include <algorithm>

namespace quarry::ui {

// ---- sort and filter of a data tab (H11) -------------------------------------------------------

namespace {

struct FilterOperator
{
    const char *name;
    const char *label;
    ColumnFilter::Op op;
    bool needsValue;
};

// The labels are translated by filterOperators().
// clang-format off
constexpr FilterOperator kFilterOperators[] = {
    { "equals", QT_TRANSLATE_NOOP("quarry::ui::QueryController", "equals"),
      ColumnFilter::Op::Equals, true },
    { "notEquals", QT_TRANSLATE_NOOP("quarry::ui::QueryController", "does not equal"),
      ColumnFilter::Op::NotEquals, true },
    { "contains", QT_TRANSLATE_NOOP("quarry::ui::QueryController", "contains"),
      ColumnFilter::Op::Contains, true },
    { "startsWith", QT_TRANSLATE_NOOP("quarry::ui::QueryController", "starts with"),
      ColumnFilter::Op::StartsWith, true },
    { "less", QT_TRANSLATE_NOOP("quarry::ui::QueryController", "is less than"),
      ColumnFilter::Op::Less, true },
    { "lessOrEqual", QT_TRANSLATE_NOOP("quarry::ui::QueryController", "is at most"),
      ColumnFilter::Op::LessOrEqual, true },
    { "greater", QT_TRANSLATE_NOOP("quarry::ui::QueryController", "is greater than"),
      ColumnFilter::Op::Greater, true },
    { "greaterOrEqual", QT_TRANSLATE_NOOP("quarry::ui::QueryController", "is at least"),
      ColumnFilter::Op::GreaterOrEqual, true },
    { "isNull", QT_TRANSLATE_NOOP("quarry::ui::QueryController", "is NULL"),
      ColumnFilter::Op::IsNull, false },
    { "isNotNull", QT_TRANSLATE_NOOP("quarry::ui::QueryController", "is not NULL"),
      ColumnFilter::Op::IsNotNull, false },
};
// clang-format on

std::optional<ColumnFilter::Op> filterOp(const QString &name)
{
    for (const FilterOperator &o : kFilterOperators)
        if (name == QLatin1String(o.name))
            return o.op;
    return std::nullopt;
}

QString filterOpName(ColumnFilter::Op op)
{
    for (const FilterOperator &o : kFilterOperators)
        if (o.op == op)
            return QLatin1String(o.name);
    return {};
}

bool sameFilters(const std::vector<ColumnFilter> &a, const std::vector<ColumnFilter> &b)
{
    return std::ranges::equal(a, b, [](const ColumnFilter &x, const ColumnFilter &y) {
        return x.column == y.column && x.op == y.op && x.value == y.value;
    });
}

} // namespace

QVariantList QueryController::filterOperators()
{
    QVariantList out;
    for (const FilterOperator &o : kFilterOperators) {
        QVariantMap item;
        item.insert(QStringLiteral("op"), QLatin1String(o.name));
        item.insert(QStringLiteral("label"), tr(o.label));
        item.insert(QStringLiteral("needsValue"), o.needsValue);
        out << item;
    }
    return out;
}

bool QueryController::parseFilters(Tab &t, const QVariantList &items,
                                   std::vector<ColumnFilter> &out) const
{
    out.reserve(static_cast<size_t>(items.size()));
    for (const QVariant &item : items) {
        const QVariantMap f = item.toMap();
        const auto op = filterOp(f.value(QStringLiteral("op")).toString());
        const QString column = f.value(QStringLiteral("column")).toString();
        if (!op || column.isEmpty()) {
            t.state->edits()->setLastError(tr("The filter is not valid."));
            return false;
        }
        out.push_back(ColumnFilter { column, *op, f.value(QStringLiteral("value")).toString() });
    }
    return true;
}

void QueryController::recordViewSnapshot(Tab &t)
{
    ViewSnapshot snap { t.filters, t.whereExpression, t.sorts, t.state->filterOrigin() };
    if (t.viewHistoryIndex >= 0
        && static_cast<std::size_t>(t.viewHistoryIndex) < t.viewHistory.size()
        && t.viewHistory[static_cast<std::size_t>(t.viewHistoryIndex)] == snap) {
        return;
    }
    const std::size_t keep
        = t.viewHistoryIndex >= 0 ? static_cast<std::size_t>(t.viewHistoryIndex) + 1 : 0;
    if (keep < t.viewHistory.size())
        t.viewHistory.resize(keep);
    t.viewHistory.push_back(std::move(snap));
    if (t.viewHistory.size() > kMaxViewHistory)
        t.viewHistory.erase(t.viewHistory.begin());
    t.viewHistoryIndex = static_cast<int>(t.viewHistory.size()) - 1;
}

bool QueryController::navigateViewHistory(const QString &tabId, int delta)
{
    Tab *t = find(tabId);
    if (t == nullptr || !t->table)
        return false;
    const int target = t->viewHistoryIndex + delta;
    if (target < 0 || static_cast<std::size_t>(target) >= t->viewHistory.size())
        return false;
    if (t->applying) {
        announce(tabId, tr("Saving changes, please wait."), false);
        return false;
    }
    if (t->state->edits()->pendingCount() > 0) {
        const QString said = tr("Save or discard the pending changes before sorting or filtering.");
        announce(tabId, said, true);
        return false;
    }
    t->viewHistoryIndex = target;
    const ViewSnapshot &snap = t->viewHistory[static_cast<std::size_t>(target)];
    t->filters = snap.filters;
    t->whereExpression = snap.whereExpression;
    t->sorts = snap.sorts;
    t->state->setFilterOrigin(snap.filterOrigin);
    t->awaitingApply = false;
    onDataRequested(tabId);
    emit viewHistoryChanged(tabId);
    announce(tabId, delta < 0 ? tr("Navigated back") : tr("Navigated forward"), false);
    return true;
}

bool QueryController::setDataView(const QString &tabId, const QVariantMap &view)
{
    Tab *t = find(tabId);
    if (t == nullptr || !t->table)
        return false;
    if (t->applying) {
        announce(tabId, tr("Saving changes, please wait."), false);
        return false;
    }
    if (t->state->edits()->pendingCount() > 0) {
        const QString said = tr("Save or discard the pending changes before sorting or filtering.");
        announce(tabId, said, true);
        return false;
    }
    std::vector<ColumnFilter> filters;
    if (!parseFilters(*t, view.value(QStringLiteral("filters")).toList(), filters))
        return false;
    std::vector<SortKey> sorts;
    if (view.contains(QStringLiteral("sorts"))) {
        const QVariantList items = view.value(QStringLiteral("sorts")).toList();
        sorts.reserve(static_cast<std::size_t>(items.size()));
        for (const QVariant &item : items) {
            const QVariantMap s = item.toMap();
            const QString col = s.value(QStringLiteral("column")).toString();
            if (col.isEmpty()) {
                t->state->edits()->setLastError(tr("The sort is not valid."));
                return false;
            }
            sorts.push_back(SortKey { col, s.value(QStringLiteral("descending")).toBool() });
        }
    } else {
        const QString sortColumn = view.value(QStringLiteral("sortColumn")).toString();
        if (!sortColumn.isEmpty())
            sorts.push_back(
                SortKey { sortColumn, view.value(QStringLiteral("descending")).toBool() });
    }
    // The condition is checked before anything changes: a refused one leaves the view as it was.
    auto where = TableQueryBuilder::validateWhere(view.value(QStringLiteral("where")).toString());
    if (!where) {
        announce(tabId, where.error().message, true);
        emit viewFailed(tabId, where.error().message);
        return false;
    }
    // The text "Filtered from ..." describes the filters: other filters, other text.
    if (!sameFilters(filters, t->filters))
        t->state->setFilterOrigin({});
    t->filters = std::move(filters);
    t->sorts = std::move(sorts);
    t->whereExpression = std::move(*where);
    t->awaitingApply = false;
    recordViewSnapshot(*t);
    onDataRequested(tabId); // a new plan replaces (and cancels) the running one
    emit viewHistoryChanged(tabId);
    return true;
}

bool QueryController::cycleSort(const QString &tabId, const QString &column)
{
    Tab *t = find(tabId);
    if (t == nullptr || !t->table || column.isEmpty())
        return false;
    QVariantMap view = dataViewOf(tabId);
    QVariantList sorts;
    QString said;
    if (t->sorts.size() != 1 || t->sorts[0].column != column) {
        sorts << QVariantMap { { QStringLiteral("column"), column },
                               { QStringLiteral("descending"), false } };
        said = tr("Sorted by %1, ascending").arg(column);
    } else if (!t->sorts[0].descending) {
        sorts << QVariantMap { { QStringLiteral("column"), column },
                               { QStringLiteral("descending"), true } };
        said = tr("Sorted by %1, descending").arg(column);
    } else {
        said = tr("Sort removed");
    }
    view.insert(QStringLiteral("sorts"), sorts);
    if (!setDataView(tabId, view))
        return false;
    announce(tabId, said, false);
    return true;
}

bool QueryController::setColumnSort(const QString &tabId, const QString &column, bool descending)
{
    Tab *t = find(tabId);
    if (t == nullptr || !t->table || column.isEmpty())
        return false;
    QVariantMap view = dataViewOf(tabId);
    QVariantList sorts;
    bool updated = false;
    for (const SortKey &s : t->sorts) {
        if (s.column == column) {
            sorts << QVariantMap { { QStringLiteral("column"), column },
                                   { QStringLiteral("descending"), descending } };
            updated = true;
        } else {
            sorts << QVariantMap { { QStringLiteral("column"), s.column },
                                   { QStringLiteral("descending"), s.descending } };
        }
    }
    if (!updated) {
        sorts << QVariantMap { { QStringLiteral("column"), column },
                               { QStringLiteral("descending"), descending } };
    }
    view.insert(QStringLiteral("sorts"), sorts);
    if (!setDataView(tabId, view))
        return false;
    const QString said = descending ? tr("Sorted by %1, descending").arg(column)
                                    : tr("Sorted by %1, ascending").arg(column);
    announce(tabId, said, false);
    return true;
}

bool QueryController::removeColumnSort(const QString &tabId, const QString &column)
{
    Tab *t = find(tabId);
    if (t == nullptr || !t->table || column.isEmpty())
        return false;
    QVariantMap view = dataViewOf(tabId);
    QVariantList sorts;
    bool removed = false;
    for (const SortKey &s : t->sorts) {
        if (s.column == column)
            removed = true;
        else
            sorts << QVariantMap { { QStringLiteral("column"), s.column },
                                   { QStringLiteral("descending"), s.descending } };
    }
    if (!removed)
        return false;
    view.insert(QStringLiteral("sorts"), sorts);
    if (!setDataView(tabId, view))
        return false;
    announce(tabId, tr("Sort removed for %1").arg(column), false);
    return true;
}

bool QueryController::addColumnFilter(const QString &tabId, const QString &column,
                                      const QString &op, const QString &value)
{
    Tab *t = find(tabId);
    if (t == nullptr || !t->table || column.isEmpty() || !filterOp(op))
        return false;
    QVariantMap view = dataViewOf(tabId);
    QVariantList filters = view.value(QStringLiteral("filters")).toList();
    QVariantMap entry;
    entry.insert(QStringLiteral("column"), column);
    entry.insert(QStringLiteral("op"), op);
    entry.insert(QStringLiteral("value"), value);
    bool exists = false;
    for (const QVariant &item : filters) {
        const QVariantMap m = item.toMap();
        if (m.value(QStringLiteral("column")).toString() == column
            && m.value(QStringLiteral("op")).toString() == op
            && m.value(QStringLiteral("value")).toString() == value) {
            exists = true;
            break;
        }
    }
    if (!exists)
        filters << entry;
    view.insert(QStringLiteral("filters"), filters);
    if (!setDataView(tabId, view))
        return false;
    announce(tabId, tr("Filter added for %1").arg(column), false);
    return true;
}

bool QueryController::clearColumnFilters(const QString &tabId, const QString &column)
{
    Tab *t = find(tabId);
    if (t == nullptr || !t->table || column.isEmpty())
        return false;
    QVariantMap view = dataViewOf(tabId);
    QVariantList kept;
    bool removed = false;
    for (const ColumnFilter &f : t->filters) {
        if (f.column == column) {
            removed = true;
        } else {
            QVariantMap item;
            item.insert(QStringLiteral("column"), f.column);
            item.insert(QStringLiteral("op"), filterOpName(f.op));
            item.insert(QStringLiteral("value"), f.value);
            kept << item;
        }
    }
    if (!removed)
        return false;
    view.insert(QStringLiteral("filters"), kept);
    if (!setDataView(tabId, view))
        return false;
    announce(tabId, tr("Filters cleared for %1").arg(column), false);
    return true;
}

bool QueryController::hasColumnFilter(const QString &tabId, const QString &column) const
{
    const auto it = m_tabStates.find(tabId);
    if (it == m_tabStates.end() || !it->second->table || column.isEmpty())
        return false;
    return std::ranges::any_of(it->second->filters,
                               [&](const ColumnFilter &f) { return f.column == column; });
}

QString QueryController::filterName(const QString &tabId, const QString &column) const
{
    const auto it = m_tabStates.find(tabId);
    const ISqlDialect *dialect = it != m_tabStates.end() ? dialectOf(*it->second) : nullptr;
    if (dialect == nullptr)
        return column;
    static const QRegularExpression plain(QStringLiteral("^[a-z_][a-z0-9_]*$"));
    if (plain.match(column).hasMatch()
        && !dialect->keywords().contains(column, Qt::CaseInsensitive))
        return column;
    return dialect->quoteIdentifier(column);
}

bool QueryController::canGoBack(const QString &tabId) const
{
    const auto it = m_tabStates.find(tabId);
    return it != m_tabStates.end() && it->second->table && it->second->viewHistoryIndex > 0;
}

bool QueryController::canGoForward(const QString &tabId) const
{
    const auto it = m_tabStates.find(tabId);
    if (it == m_tabStates.end() || !it->second->table)
        return false;
    const Tab &t = *it->second;
    return t.viewHistoryIndex >= 0
        && static_cast<std::size_t>(t.viewHistoryIndex) + 1 < t.viewHistory.size();
}

bool QueryController::goBack(const QString &tabId)
{
    return navigateViewHistory(tabId, -1);
}

bool QueryController::goForward(const QString &tabId)
{
    return navigateViewHistory(tabId, 1);
}

bool QueryController::setRelatedView(const QString &tabId, const QVariantMap &view,
                                     const QString &origin)
{
    if (!setDataView(tabId, view))
        return false;
    if (Tab *t = find(tabId); t != nullptr) {
        t->state->setFilterOrigin(origin);
        if (t->viewHistoryIndex >= 0
            && static_cast<std::size_t>(t->viewHistoryIndex) < t->viewHistory.size()) {
            t->viewHistory[static_cast<std::size_t>(t->viewHistoryIndex)].filterOrigin = origin;
        }
    }
    return true;
}

bool QueryController::presetDataView(const QString &connectionId, const QStringList &parts,
                                     const QVariantMap &view, const QString &origin)
{
    InitialView initial;
    initial.connectionId = connectionId;
    initial.parts = parts;
    initial.origin = origin;
    for (const QVariant &item : view.value(QStringLiteral("filters")).toList()) {
        const QVariantMap f = item.toMap();
        const auto op = filterOp(f.value(QStringLiteral("op")).toString());
        const QString column = f.value(QStringLiteral("column")).toString();
        if (!op || column.isEmpty())
            return false;
        initial.filters.push_back(
            ColumnFilter { column, *op, f.value(QStringLiteral("value")).toString() });
    }
    m_initialView = std::move(initial);
    return true;
}

std::optional<TableQuery> QueryController::viewQueryOf(const QString &tabId) const
{
    const auto it = m_tabStates.find(tabId);
    if (it == m_tabStates.end())
        return std::nullopt;
    const Tab &t = *it->second;
    if (!t.table)
        return std::nullopt;
    TableQuery query;
    query.table = *t.table;
    query.filters = t.filters;
    query.whereExpression = t.whereExpression;
    query.sorts = t.sorts;
    return query;
}

bool QueryController::hasDataView(const QString &tabId) const
{
    const auto it = m_tabStates.find(tabId);
    if (it == m_tabStates.end() || !it->second->table)
        return false;
    const Tab &t = *it->second;
    return !t.filters.empty() || !t.whereExpression.isEmpty() || !t.sorts.empty();
}

QVariantMap QueryController::dataViewOf(const QString &tabId) const
{
    const auto it = m_tabStates.find(tabId);
    if (it == m_tabStates.end() || !it->second->table)
        return {};
    const Tab &t = *it->second;
    QVariantList filters;
    for (const ColumnFilter &f : t.filters) {
        QVariantMap item;
        item.insert(QStringLiteral("column"), f.column);
        item.insert(QStringLiteral("op"), filterOpName(f.op));
        item.insert(QStringLiteral("value"), f.value);
        filters << item;
    }
    QVariantList sorts;
    for (const SortKey &s : t.sorts) {
        QVariantMap item;
        item.insert(QStringLiteral("column"), s.column);
        item.insert(QStringLiteral("descending"), s.descending);
        sorts << item;
    }
    QVariantMap out;
    out.insert(QStringLiteral("sortColumn"), t.sorts.empty() ? QString() : t.sorts[0].column);
    out.insert(QStringLiteral("descending"), !t.sorts.empty() && t.sorts[0].descending);
    out.insert(QStringLiteral("sorts"), sorts);
    out.insert(QStringLiteral("filters"), filters);
    out.insert(QStringLiteral("where"), t.whereExpression);
    return out;
}

} // namespace quarry::ui
