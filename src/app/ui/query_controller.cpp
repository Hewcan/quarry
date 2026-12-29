#include "query_controller.h"

#include "connection_controller.h"
#include "editor_tabs_model.h"
#include "history_model.h"
#include "query_controller_text.h"

#include <quarry/change_set.h>
#include <quarry/sql_safety.h>
#include <quarry/text_format.h>

#include <QClipboard>
#include <QGuiApplication>
#include <QMetaObject>
#include <QTimer>

#include <algorithm>
#include <memory>

namespace quarry::ui {

namespace {

constexpr int kPreviewChars = 160;

} // namespace

QString kindText(ErrorKind kind)
{
    switch (kind) {
    case ErrorKind::Connection:
        return QueryController::tr("Connection error");
    case ErrorKind::Authentication:
        return QueryController::tr("Authentication error");
    case ErrorKind::Timeout:
        return QueryController::tr("Timeout");
    case ErrorKind::Cancelled:
        return QueryController::tr("Cancelled");
    case ErrorKind::Syntax:
        return QueryController::tr("Syntax error");
    case ErrorKind::Permission:
        return QueryController::tr("Permission denied");
    case ErrorKind::Constraint:
        return QueryController::tr("Constraint violation");
    case ErrorKind::NotFound:
        return QueryController::tr("Not found");
    case ErrorKind::Unsupported:
        return QueryController::tr("Not supported");
    case ErrorKind::Driver:
        return QueryController::tr("Database error");
    case ErrorKind::Internal:
        break;
    }
    return QueryController::tr("Internal error");
}

QString preview(const QString &sql)
{
    QString one = sql.simplified();
    if (one.size() > kPreviewChars)
        one = one.left(kPreviewChars) + QStringLiteral("â€¦");
    return one;
}

bool isWordChar(QChar c)
{
    return c.isLetterOrNumber() || c == QLatin1Char('_');
}

Error gone()
{
    return Error {
        ErrorKind::NotFound, QueryController::tr("This connection no longer exists."), {}, {}, {}
    };
}

QueryController::QueryController(QObject *parent)
    : QObject(parent)
    , m_none(new QueryState(this))
    , m_current(m_none)
{
    m_parsePool.setMaxThreadCount(1);
}

void QueryController::setTabs(EditorTabsModel *tabs)
{
    if (tabs == m_tabs)
        return;
    if (m_tabs)
        m_tabs->disconnect(this);
    m_tabs = tabs;
    if (m_tabs) {
        connect(m_tabs, &EditorTabsModel::runRequested, this, &QueryController::onRunRequested);
        connect(m_tabs, &EditorTabsModel::dataRequested, this, &QueryController::onDataRequested);
        connect(m_tabs, &QAbstractItemModel::rowsRemoved, this, &QueryController::sync);
        connect(m_tabs, &QAbstractItemModel::modelReset, this, &QueryController::sync);
        // Connection changes (also when the connection is deleted) arrive as dataChanged.
        connect(m_tabs, &QAbstractItemModel::dataChanged, this, &QueryController::sync);
        connect(m_tabs, &EditorTabsModel::currentIndexChanged, this, &QueryController::sync);
        connect(m_tabs, &EditorTabsModel::countChanged, this, &QueryController::sync);
        connect(m_tabs, &QObject::destroyed, this, [this] { m_tabs = nullptr; });
    }
    sync();
    emit tabsChanged();
}

void QueryController::setHistory(HistoryModel *history)
{
    if (history == m_history)
        return;
    if (m_history)
        m_history->disconnect(this);
    m_history = history;
    if (m_history)
        connect(m_history, &QObject::destroyed, this, [this] { m_history = nullptr; });
    emit historyChanged();
}

void QueryController::recordStatement(const Tab &t, bool success, qint64 durationMs, qint64 rows,
                                      const QString &errorMessage)
{
    // The select behind a data tab is not something the user wrote.
    if (m_history == nullptr || !t.plan || t.plan->data || t.next >= t.plan->ranges.size())
        return;
    const Range &r = t.plan->ranges.at(t.next);
    const QString sql = (r.original.isEmpty() ? r.sql : r.original).trimmed();
    const QUuid connection = QUuid::fromString(t.plan->connectionId);
    if (sql.isEmpty() || connection.isNull())
        return;
    HistoryEntry e;
    e.connectionId = connection;
    e.sql = sql;
    e.executedAt = t.statementStart;
    e.durationMs = durationMs;
    e.rows = rows;
    e.success = success;
    e.errorMessage = errorMessage;
    m_history->record(e);
}

ConnectionController *QueryController::connections() const
{
    return m_tabs ? m_tabs->connections() : nullptr;
}

void QueryController::bindConnections()
{
    ConnectionController *c = connections();
    if (c == m_connections)
        return;
    // Disconnecting by handle is safe even if the old controller is gone.
    for (const QMetaObject::Connection &link : std::as_const(m_connectionLinks))
        disconnect(link);
    m_connectionLinks.clear();
    m_connections = c;
    if (c) {
        m_connectionLinks = { connect(c, &ConnectionController::passwordAvailable, this,
                                      &QueryController::onPasswordAvailable),
                              connect(c, &ConnectionController::passwordUnavailable, this,
                                      &QueryController::onPasswordUnavailable),
                              connect(c->preflight(), &ConnectionPreflight::ready, this,
                                      &QueryController::onPreflightReady),
                              connect(c->preflight(), &ConnectionPreflight::failed, this,
                                      &QueryController::onPreflightFailed),
                              connect(c->preflight(), &ConnectionPreflight::cancelled, this,
                                      &QueryController::onPreflightCancelled) };
    }
}

int QueryController::sessionCount() const
{
    return static_cast<int>(std::ranges::count_if(
        m_tabStates, [](const auto &entry) { return entry.second->session != nullptr; }));
}

// ---- tabs --------------------------------------------------------------------------------------

int QueryController::rowOf(const QString &tabId) const
{
    if (!m_tabs || tabId.isEmpty())
        return -1;
    for (int i = 0; i < m_tabs->count(); ++i)
        if (m_tabs->idOf(i) == tabId)
            return i;
    return -1;
}

QString QueryController::title(const QString &tabId) const
{
    const int row = rowOf(tabId);
    return m_tabs && row >= 0 ? m_tabs->titleOf(row) : QString();
}

QueryController::Tab *QueryController::find(const QString &tabId)
{
    const auto it = m_tabStates.find(tabId);
    return it == m_tabStates.end() ? nullptr : it->second.get();
}

QueryController::Tab &QueryController::tabFor(const QString &tabId)
{
    auto &slot = m_tabStates[tabId];
    if (!slot) {
        slot = std::make_unique<Tab>();
        slot->id = tabId;
        slot->state = new QueryState(this);
        slot->state->setPanelOpen(m_panelsOpen);
        connect(slot->state, &QueryState::fetchRequested, this,
                [this, id = tabId](qsizetype rows) { onFetchRequested(id, rows); });
    }
    return *slot;
}

void QueryController::setAllPanelsOpen(bool open)
{
    m_panelsOpen = open;
    m_none->setPanelOpen(open);
    for (const auto &[id, tab] : m_tabStates)
        tab->state->setPanelOpen(open);
}

QueryState *QueryController::stateOf(const QString &tabId)
{
    return rowOf(tabId) < 0 ? nullptr : tabFor(tabId).state;
}

bool QueryController::hasSession(const QString &tabId) const
{
    const auto it = m_tabStates.find(tabId);
    return it != m_tabStates.end() && it->second->session != nullptr;
}

QString QueryController::resultSqlOf(const QString &tabId) const
{
    const auto it = m_tabStates.find(tabId);
    if (it == m_tabStates.end())
        return {};
    // The selected result tab, when there are any.
    const ResultSet *set = it->second->state->currentSet();
    return set ? set->sql : it->second->resultSql;
}

QVariantList QueryController::resultParametersOf(const QString &tabId) const
{
    const auto it = m_tabStates.find(tabId);
    if (it == m_tabStates.end())
        return {};
    const ResultSet *set = it->second->state->currentSet();
    return set ? set->parameters : it->second->resultParameters;
}

QVariantMap QueryController::currentSqlInfoOf(const QString &tabId) const
{
    const auto it = m_tabStates.find(tabId);
    if (it == m_tabStates.end())
        return {};
    const Tab &t = *it->second;
    const ResultSet *set = t.state->currentSet();
    QString sql = set ? set->sql : t.resultSql;
    QVariantList rawParams = set ? set->parameters : t.resultParameters;
    if (t.plan && t.plan->data && t.next < t.plan->ranges.size()
        && !t.plan->ranges.at(t.next).sql.isEmpty()) {
        sql = t.plan->ranges.at(t.next).sql;
        rawParams = t.plan->ranges.at(t.next).parameters;
    } else if (sql.isEmpty() && t.table) {
        if (const ISqlDialect *dialect = dialectOf(t)) {
            if (const auto query = viewQueryOf(tabId)) {
                if (const auto stmt = TableQueryBuilder::select(*dialect, *query)) {
                    sql = stmt->sql;
                    rawParams = stmt->parameters;
                }
            }
        }
    }
    QVariantList parameters;
    int k = 0;
    for (const QVariant &v : rawParams) {
        const bool isNull = v.isNull();
        QString quoted = v.toString();
        quoted.replace(QLatin1Char('\''), QStringLiteral("''"));
        const QString text
            = isNull ? QStringLiteral("NULL") : QLatin1Char('\'') + quoted + QLatin1Char('\'');
        parameters.append(
            QVariantMap { { QStringLiteral("number"), ++k }, { QStringLiteral("text"), text } });
    }
    return QVariantMap { { QStringLiteral("sql"), sql },
                         { QStringLiteral("parameters"), parameters } };
}

bool QueryController::copyAs(QObject *model, const QString &tabId, const QString &format, int top,
                             int left, int bottom, int right, bool header) const
{
    static const QHash<QString, TextFormat> kFormats {
        { QStringLiteral("csv"), TextFormat::Csv },
        { QStringLiteral("tsv"), TextFormat::Tsv },
        { QStringLiteral("markdown"), TextFormat::Markdown },
        { QStringLiteral("json"), TextFormat::Json },
        { QStringLiteral("text"), TextFormat::PlainText },
        { QStringLiteral("insert"), TextFormat::SqlInsert },
        { QStringLiteral("in"), TextFormat::SqlInList },
    };
    const auto *edits = qobject_cast<const TableEditModel *>(model);
    const ResultTableModel *results
        = edits != nullptr ? edits->base() : qobject_cast<const ResultTableModel *>(model);
    if (results == nullptr || !kFormats.contains(format))
        return false;
    const int rows = edits != nullptr ? edits->rowCount() : results->rows();
    top = std::max(top, 0);
    left = std::max(left, 0);
    bottom = std::min(bottom, rows - 1);
    right = std::min(right, results->columns() - 1);
    if (top > bottom || left > right
        || static_cast<qint64>(bottom - top + 1) * (right - left + 1)
            > ResultTableModel::kMaxCopyCells)
        return false;

    TextTable data;
    for (int c = left; c <= right; ++c) {
        data.columns << results->columnName(c);
        const QString kind = results->columnTypeKind(c);
        const ValueType type = results->valueType(c);
        const bool number = type == ValueType::Int64 || type == ValueType::Double
            || type == ValueType::Decimal || kind == u"number";
        data.kinds.push_back(type == ValueType::Bool ? TextTable::Kind::Boolean
                                 : kind == u"json"   ? TextTable::Kind::Json
                                 : kind == u"binary" ? TextTable::Kind::Binary
                                 : number            ? TextTable::Kind::Number
                                                     : TextTable::Kind::Text);
    }
    for (int r = top; r <= bottom; ++r) {
        auto &row = data.rows.emplace_back();
        for (int c = left; c <= right; ++c)
            row.push_back(edits != nullptr ? edits->valueAt(r, c) : results->valueAt(r, c));
    }

    // The engine's quoting when the tab has one; the INSERTs of a data tab name its table.
    const ISqlDialect *dialect = nullptr;
    QString table = QStringLiteral("export_table");
    if (const auto it = m_tabStates.find(tabId); it != m_tabStates.end()) {
        dialect = dialectOf(*it->second);
        const auto &object = it->second->table;
        if (dialect != nullptr && object)
            table = dialect->qualifiedName(*object);
    }
    return copyTextToClipboard(formatText(kFormats.value(format), data, header, dialect, table));
}

QString QueryController::clipboardText() const
{
    if (const QClipboard *cb = QGuiApplication::clipboard())
        return cb->text();
    return {};
}

bool QueryController::copyTextToClipboard(const QString &text) const
{
    if (QClipboard *cb = QGuiApplication::clipboard()) {
        cb->setText(text);
        return true;
    }
    return false;
}

QStringList QueryController::tabIds() const
{
    QStringList ids;
    for (const auto &entry : m_tabStates)
        ids.append(entry.first);
    return ids;
}

void QueryController::updateCurrent()
{
    QueryState *s = m_none;
    if (m_tabs) {
        const QString id = m_tabs->idOf(m_tabs->currentIndex());
        if (!id.isEmpty())
            s = tabFor(id).state;
    }
    if (s == m_current)
        return;
    m_current = s;
    emit currentChanged();
}

// A tab that is gone, or whose connection changed, loses its session, its plan and its results.
void QueryController::sync()
{
    if (!m_tabs)
        return;
    const int before = sessionCount();
    for (const QString &id : tabIds()) {
        Tab *t = find(id);
        if (t == nullptr)
            continue;
        const int row = rowOf(id);
        if (row < 0) {
            dropPlan(*t);
            closeSession(*t);
            if (t->countSession != nullptr) {
                t->countSession->cancel();
                dropCount(*t);
            }
            if (t->state == m_current) {
                m_current = m_none;
                emit currentChanged();
            }
            t->state->deleteLater();
            m_tabStates.erase(id);
        } else if (!t->connectionId.isEmpty()
                   && (m_tabs->connectionIdOf(row) != t->connectionId
                       || m_tabs->databaseOf(row) != t->database)) {
            dropPlan(*t);
            closeSession(*t);
            stopCount(*t);
            t->connectionId.clear();
            t->resultSql.clear();
            t->resultParameters.clear();
            t->state->reset();
        }
    }
    updateCurrent();
    if (sessionCount() != before)
        emit sessionsChanged();
}

void QueryController::dropPreflight(Tab &t)
{
    if (t.preflight == 0)
        return;
    if (ConnectionController *conns = connections())
        conns->preflight()->cancel(t.preflight);
    t.preflight = 0;
}

void QueryController::dropPlan(Tab &t)
{
    dropPreflight(t);
    t.plan.reset();
    t.pending.reset();
    t.unresolved.reset();
    t.stage = Stage::None;
    t.cancelRequested = false;
    t.ops.clear();
}

void QueryController::closeSession(Tab &t)
{
    t.opening = false;
    t.ops.clear();
    t.acceptRows = false;
    t.keyRequest = 0;
    t.product.clear();
    t.explainText.clear();
    // Closing the connection discards what was not committed (the UI asked before).
    t.txBeginSent = false;
    t.txEnding = 0;
    if (t.state != nullptr)
        t.state->setTransaction(t.state->manualTransaction(), false, 0, {});
    if (t.applying && t.state != nullptr)
        t.state->edits()->setSaving(false); // the transaction ends on the worker; nobody waits
    t.applying = false;
    t.awaitingApply = false;
    if (t.session == nullptr)
        return;
    Session *s = t.session;
    t.session = nullptr;
    s->disconnect(this);
    // The session ends on its own thread; it is deleted once it says so.
    connect(s, &Session::closed, s, &QObject::deleteLater);
    s->close();
}

int QueryController::reconnect(const QString &connectionId)
{
    const int before = sessionCount();
    int kept = 0;
    for (const QString &id : tabIds()) {
        Tab *t = find(id);
        if (t == nullptr || t->connectionId != connectionId)
            continue;
        t->state->setConnectionLost(false);
        stopCount(*t); // it runs on the session of the tree, which is about to be replaced
        if (t->session == nullptr)
            continue;
        if (t->plan || t->applying || !t->ops.isEmpty() || t->txBeginSent
            || t->state->transactionOpen()) {
            ++kept;
            continue;
        }
        closeSession(*t);
    }
    if (sessionCount() != before)
        emit sessionsChanged();
    return kept;
}

int QueryController::clampDataPageRows(int rows)
{
    return std::clamp(rows, kMinDataPageRows, kMaxDataPageRows);
}

void QueryController::setDataPageRows(int rows)
{
    rows = clampDataPageRows(rows);
    if (rows == m_dataPageRows)
        return;
    m_dataPageRows = rows;
    emit dataPageRowsChanged();
}

// ---- data tabs ---------------------------------------------------------------------------------

void QueryController::onDataRequested(const QString &tabId)
{
    bindConnections();
    const int row = rowOf(tabId);
    ConnectionController *conns = connections();
    if (row < 0 || conns == nullptr)
        return;
    const auto table = m_tabs->tableOf(row);
    if (!table)
        return;
    Tab &t = tabFor(tabId);
    t.table = table;
    if (m_initialView && m_initialView->connectionId == m_tabs->connectionIdOf(row)
        && m_initialView->parts == table->parts) {
        t.filters = std::move(m_initialView->filters);
        t.sorts.clear();
        t.whereExpression.clear();
        t.state->setFilterOrigin(m_initialView->origin);
        m_initialView.reset();
    }
    if (t.viewHistory.empty()) {
        recordViewSnapshot(t);
        emit viewHistoryChanged(tabId);
    }
    // A count of the previous view is stale; its session is told to stop.
    stopCount(t);
    t.state->results()->setPageRows(m_dataPageRows);
    Plan plan;
    plan.data = true;
    plan.total = 1;
    plan.connectionId = m_tabs->connectionIdOf(row);
    plan.ranges.push_back(Range {}); // its sql is filled in by requestKey()
    t.state->edits()->setLastError({});
    const auto profile = conns->model()->profile(QUuid::fromString(plan.connectionId));
    if (!profile) {
        t.plan = std::move(plan);
        t.next = 0;
        t.state->begin();
        failPlan(t, gone());
        return;
    }
    plan.production = profile->production;
    plan.connectionName = profile->name;
    start(t, std::move(plan));
}

void QueryController::reload(const QString &tabId)
{
    Tab *t = find(tabId);
    if (t == nullptr || !t->table)
        return;
    if (t->applying) {
        announce(tabId, tr("Saving changes, please wait."), false);
        return;
    }
    t->awaitingApply = false;
    t->afterSave = false;
    t->state->edits()->discardAll();
    onDataRequested(tabId);
}

// A read of the table ended without replacing the rows on show (it failed or was cancelled): they
// stay, and the changes that were saved are no longer pending.
void QueryController::endReload(Tab &t)
{
    t.state->results()->abandonStale();
    if (t.afterSave) {
        t.afterSave = false;
        t.state->edits()->discardAll();
    }
}

const ISqlDialect *QueryController::dialectOf(const Tab &t) const
{
    ConnectionController *conns = connections();
    if (conns == nullptr)
        return nullptr;
    const auto profile = conns->model()->profile(QUuid::fromString(t.connectionId));
    if (!profile)
        return nullptr;
    // A connection that is open has its plugin loaded; otherwise it loads in the background and
    // the caller sees "no dialect" until then.
    IDatabaseProvider *provider = conns->providerNow(profile->providerId);
    return provider ? &provider->dialect() : nullptr;
}

// The key of a table comes from the columns folder of the tree (Session::children): the column
// nodes say "PK" in their detail. shortcut: Session has no describe(); ask core for one if that
// detail text ever stops being a stable contract.
void QueryController::requestKey(Tab &t)
{
    const ISqlDialect *dialect = dialectOf(t);
    if (dialect == nullptr || !t.table || t.session == nullptr) {
        failPlan(
            t,
            Error {
                ErrorKind::Internal, tr("The database engine could not be loaded."), {}, {}, {} });
        return;
    }
    if (t.table->kind != ObjectKind::Table) {
        TableEditModel::Config config;
        config.table = *t.table;
        config.readOnlyReason = t.table->kind == ObjectKind::View
            ? tr("This is a view, so it is read-only.")
            : tr("This is a materialized view, so it is read-only.");
        if (!writeSelect(t, *dialect, std::nullopt))
            return;
        t.state->edits()->configure(config);
        runNext(t);
        return;
    }
    t.keyRequest = t.session->children(ObjectPath {
        t.table->parts + QStringList { QStringLiteral("Columns") }, ObjectKind::Folder });
}

void QueryController::onChildren(const QString &tabId, quint64 requestId,
                                 const std::vector<SchemaNode> &nodes)
{
    Tab *t = find(tabId);
    if (t == nullptr || !t->plan || !t->plan->data || t->keyRequest == 0
        || requestId != t->keyRequest)
        return;
    t->keyRequest = 0;
    const ISqlDialect *dialect = dialectOf(*t);
    if (dialect == nullptr || !t->table) {
        failPlan(
            *t,
            Error {
                ErrorKind::Internal, tr("The database engine could not be loaded."), {}, {}, {} });
        return;
    }
    QStringList primary;
    QStringList notNull;
    QSet<QString> names;
    for (const SchemaNode &n : nodes) {
        names.insert(n.name.toLower());
        if (n.detail.contains(QLatin1String("NOT NULL")))
            notNull.append(n.name);
        if (n.detail.split(QLatin1Char(' '), Qt::SkipEmptyParts).contains(QLatin1String("PK")))
            primary.append(n.name);
    }
    TableEditModel::Config config;
    config.table = *t->table;
    config.supportsSetDefault = dialect->supportsSetDefault();
    config.notNullColumns = notNull;
    std::optional<QString> hidden;
    if (!primary.isEmpty()) {
        config.keyKind = RowKey::Kind::PrimaryKey;
        config.keyColumns = primary;
    } else {
        QString identifier;
        if (const auto id = dialect->rowIdentifier()) {
            identifier = *id;
            if (id->compare(QLatin1String("rowid"), Qt::CaseInsensitive) == 0
                && names.contains(id->toLower())) {
                // SQLite: a column called rowid hides the alias; its other names still reach the
                // row.
                identifier.clear();
                for (const QString &alias : { QStringLiteral("_rowid_"), QStringLiteral("oid") })
                    if (identifier.isEmpty() && !names.contains(alias))
                        identifier = alias;
            } else if (names.contains(id->toLower())) {
                identifier.clear();
            }
        }
        if (identifier.isEmpty()) {
            config.readOnlyReason
                = tr("This table has no primary key and no usable row identifier, so it is "
                     "read-only.");
        } else {
            config.keyKind = RowKey::Kind::RowIdentifier;
            config.keyColumns = { identifier };
            config.warning = tr("This table has no primary key. Rows are identified by %1, which "
                                "can change; refresh after saving.")
                                 .arg(identifier);
            hidden = identifier;
        }
    }
    if (!writeSelect(*t, *dialect, hidden))
        return;
    t->state->edits()->configure(config);
    runNext(*t);
}

bool QueryController::writeSelect(Tab &t, const ISqlDialect &dialect,
                                  const std::optional<QString> &hidden)
{
    if (!t.table || !t.plan)
        return false;
    TableQuery query;
    query.table = *t.table;
    query.hiddenColumn = hidden;
    query.filters = t.filters;
    query.whereExpression = t.whereExpression;
    query.sorts = t.sorts;
    auto statement = TableQueryBuilder::select(dialect, query);
    if (!statement) {
        failPlan(t, statement.error());
        return false;
    }
    Range &r = t.plan->ranges[t.next];
    r.sql = statement->sql;
    r.parameters = statement->parameters;
    return true;
}

void QueryController::onChildrenFailed(const QString &tabId, quint64 requestId, const Error &error)
{
    Tab *t = find(tabId);
    if (t == nullptr || !t->plan || t->keyRequest == 0 || requestId != t->keyRequest)
        return;
    t->keyRequest = 0;
    if (error.kind == ErrorKind::Connection && retryRead(*t))
        return;
    if (error.kind == ErrorKind::Cancelled)
        finishCancelled(*t);
    else
        failPlan(*t, error);
}

int QueryController::pendingChanges(const QString &tabId)
{
    Tab *t = find(tabId);
    return t != nullptr && t->table ? t->state->edits()->pendingCount() : 0;
}

int QueryController::pendingTotal() const
{
    int total = 0;
    for (const auto &entry : m_tabStates)
        if (entry.second->table)
            total += entry.second->state->edits()->pendingCount();
    return total;
}

bool QueryController::build(Tab &t, std::vector<PlannedStatement> &statements,
                            std::vector<int> &rows)
{
    TableEditModel *edits = t.state->edits();
    statements.clear();
    rows.clear();
    const ISqlDialect *dialect = dialectOf(t);
    if (dialect == nullptr) {
        edits->setLastError(tr("The database engine could not be loaded."));
        return false;
    }
    auto built = ChangeSqlBuilder::build(*dialect, edits->target(), edits->buildEdits(&rows));
    if (!built) {
        edits->setLastError(built.error().message);
        return false;
    }
    statements = std::move(built).value();
    return true;
}

QVariantList QueryController::describe(const std::vector<PlannedStatement> &statements,
                                       const std::vector<int> &rows, const TableEditModel &edits)
{
    QVariantList out;
    int number = 0;
    for (const PlannedStatement &p : statements) {
        QVariantList parameters;
        int k = 0;
        for (const QVariant &v : p.statement.parameters) {
            const bool isNull = v.isNull();
            QString quoted = v.toString();
            quoted.replace(QLatin1Char('\''), QStringLiteral("''"));
            const QString text
                = isNull ? QStringLiteral("NULL") : QLatin1Char('\'') + quoted + QLatin1Char('\'');
            parameters.append(QVariantMap { { QStringLiteral("number"), ++k },
                                            { QStringLiteral("value"), v },
                                            { QStringLiteral("isNull"), isNull },
                                            { QStringLiteral("text"), text } });
        }
        const auto edit = static_cast<std::size_t>(p.editIndex);
        out.append(QVariantMap {
            { QStringLiteral("number"), ++number },
            { QStringLiteral("row"), edit < rows.size() ? edits.rowLabel(rows[edit]) : QString() },
            { QStringLiteral("sql"), p.statement.sql },
            { QStringLiteral("parameters"), parameters } });
    }
    return out;
}

QVariantList QueryController::previewStatements(const QString &tabId)
{
    Tab *t = find(tabId);
    if (t == nullptr || !t->table || !t->state->edits()->editable()
        || t->state->edits()->pendingCount() == 0)
        return {};
    std::vector<PlannedStatement> statements;
    std::vector<int> rows;
    if (!build(*t, statements, rows))
        return {};
    return describe(statements, rows, *t->state->edits());
}

bool QueryController::apply(const QString &tabId)
{
    Tab *t = find(tabId);
    if (t == nullptr || !t->table || t->awaitingApply || t->state->edits()->reloading())
        return false;
    if (t->applying) {
        announce(tabId, tr("Saving changes, please wait."), false);
        return false;
    }
    TableEditModel *edits = t->state->edits();
    if (!edits->editable() || edits->pendingCount() == 0) {
        announce(tabId, tr("There are no changes to save."), false);
        return false;
    }
    if (t->session == nullptr || t->plan) {
        edits->setLastError(tr("The table is still loading. Save when it has loaded."));
        announce(tabId, edits->lastError(), true);
        return false;
    }
    std::vector<PlannedStatement> statements;
    std::vector<int> rows;
    if (!build(*t, statements, rows)) {
        announce(tabId, edits->lastError(), true);
        return false;
    }
    ConnectionController *conns = connections();
    const auto profile = conns != nullptr
        ? conns->model()->profile(QUuid::fromString(t->connectionId))
        : std::nullopt;
    if (profile && profile->production) {
        t->awaitingApply = true;
        emit applyConfirmationRequested(
            { { QStringLiteral("tabId"), tabId },
              { QStringLiteral("connectionName"), profile->name },
              { QStringLiteral("count"), static_cast<int>(statements.size()) } });
        return true;
    }
    send(*t);
    return true;
}

bool QueryController::confirmApply(const QString &tabId, const QString &typedName)
{
    Tab *t = find(tabId);
    if (t == nullptr || !t->awaitingApply)
        return false;
    ConnectionController *conns = connections();
    const auto profile = conns != nullptr
        ? conns->model()->profile(QUuid::fromString(t->connectionId))
        : std::nullopt;
    if (!profile || typedName != profile->name)
        return false;
    send(*t);
    return true;
}

void QueryController::declineApply(const QString &tabId)
{
    Tab *t = find(tabId);
    if (t == nullptr || !t->awaitingApply)
        return;
    t->awaitingApply = false;
    announce(tabId, tr("Cancelled. Nothing was saved."), false);
}

// What reaches the session is built here, again, from the pending changes: the preview and the
// statements come from the same builder over the same deltas.
void QueryController::send(Tab &t)
{
    t.awaitingApply = false;
    TableEditModel *edits = t.state->edits();
    std::vector<PlannedStatement> statements;
    std::vector<int> rows;
    if (t.session == nullptr || !build(t, statements, rows)) {
        announce(t.id, edits->lastError(), true);
        return;
    }
    t.sentRows.clear();
    for (const PlannedStatement &p : statements) {
        const auto edit = static_cast<std::size_t>(p.editIndex);
        t.sentRows.push_back(edit < rows.size() ? rows[edit] : -1);
    }
    t.applying = true;
    edits->setSaving(true); // no edit, undo, discard or reload until the answer
    edits->setLastError({});
    const auto count = static_cast<int>(statements.size());
    announce(t.id, count == 1 ? tr("Saving 1 change") : tr("Saving %1 changes").arg(count), false);
    emit changesSent(t.id, describe(statements, rows, *edits));
    t.session->applyChanges(std::move(statements));
}

void QueryController::onChangesApplied(const QString &tabId, int count)
{
    Tab *t = find(tabId);
    if (t == nullptr || !t->applying)
        return;
    t->applying = false;
    t->state->edits()->setSaving(false);
    const QString text = count == 1 ? tr("Saved 1 change") : tr("Saved %1 changes").arg(count);
    // The table is read again. The saved values stay on show until the new rows replace them (the
    // reset drops the pending changes); a read that fails or is cancelled drops them in
    // endReload().
    t->awaitingApply = false;
    onDataRequested(tabId);
    t->afterSave = t->plan.has_value();
    t->state->messages()->append({ QStringLiteral("statement"), tr("Saved"), text, {}, 0, 0 });
    announce(tabId, text, false);
    emit changesSaved(tabId, count);
}

void QueryController::onChangesFailed(const QString &tabId, int index, const Error &error)
{
    Tab *t = find(tabId);
    if (t == nullptr || !t->applying)
        return;
    t->applying = false;
    TableEditModel *edits = t->state->edits();
    edits->setSaving(false);
    // The pending changes stay: whether the server applied them is not known.
    if (error.kind == ErrorKind::Connection) {
        closeSession(*t);
        t->state->setConnectionLost(true);
        emit sessionsChanged();
    }
    QString text = error.message;
    int row = -1;
    if (index >= 0 && static_cast<std::size_t>(index) < t->sentRows.size()) {
        row = t->sentRows[static_cast<std::size_t>(index)];
        text = tr("%1: %2").arg(edits->rowLabel(row), error.message);
    }
    edits->setLastError(text);
    t->state->messages()->append(
        { QStringLiteral("error"), kindText(error.kind), text, error.detail, 0, 0 });
    announce(tabId, text, true);
    if (row >= 0)
        emit edits->focusRowRequested(row);
    emit planFailed(tabId);
}

QString QueryController::transactionNoteFor(const QString &product)
{
    // MySQL and MariaDB commit the open transaction at CREATE, ALTER, DROP, TRUNCATE...
    if (product.contains(QLatin1String("MySQL"), Qt::CaseInsensitive)
        || product.contains(QLatin1String("MariaDB"), Qt::CaseInsensitive))
        return tr("On this engine, statements that change the schema (CREATE, ALTER, DROP) "
                  "commit the open transaction automatically.");
    return {};
}

bool QueryController::setTransactionMode(const QString &tabId, bool manual)
{
    Tab *t = find(tabId);
    if (t == nullptr || t->table)
        return false;
    QueryState *st = t->state;
    if (manual == st->manualTransaction())
        return true;
    if (!manual && st->transactionOpen() && st->pendingStatements() > 0) {
        announce(tabId, tr("Commit or roll back the pending statements first."), true);
        return false;
    }
    if (!manual && t->session != nullptr && st->transactionOpen()) {
        // Open but empty: nothing to lose, end it so the next statement is auto-committed.
        t->txEnding = 2;
        t->session->rollbackTransaction();
    }
    st->setTransaction(manual, st->transactionOpen(), st->pendingStatements(),
                       manual ? transactionNoteFor(t->product) : QString());
    announce(tabId,
             manual ? tr("Manual transactions on. Statements wait for Commit or Rollback.")
                    : tr("Auto-commit on."),
             false);
    return true;
}

bool QueryController::endTransaction(const QString &tabId, bool commit)
{
    Tab *t = find(tabId);
    if (t == nullptr || t->session == nullptr || !t->state->transactionOpen()) {
        announce(tabId, tr("There is no open transaction."), true);
        return false;
    }
    if (t->txEnding != 0 || t->state->running())
        return false;
    t->txEnding = commit ? 1 : 2;
    if (commit)
        t->session->commitTransaction();
    else
        t->session->rollbackTransaction();
    return true;
}

bool QueryController::commitTransaction(const QString &tabId)
{
    return endTransaction(tabId, true);
}

bool QueryController::rollbackTransaction(const QString &tabId)
{
    return endTransaction(tabId, false);
}

void QueryController::onTransactionChanged(const QString &tabId, bool active, int statements)
{
    Tab *t = find(tabId);
    if (t == nullptr)
        return;
    const int ending = std::exchange(t->txEnding, 0);
    t->txBeginSent = active;
    t->state->setTransaction(t->state->manualTransaction(), active, statements,
                             t->state->manualTransaction() ? transactionNoteFor(t->product)
                                                           : QString());
    if (!active && ending != 0)
        announce(tabId, ending == 1 ? tr("Transaction committed") : tr("Transaction rolled back"),
                 false);
}

void QueryController::onTransactionFailed(const QString &tabId, const Error &error)
{
    Tab *t = find(tabId);
    if (t == nullptr)
        return;
    t->txEnding = 0;
    t->txBeginSent = t->state->transactionOpen(); // a failed begin leaves nothing open
    if (error.kind == ErrorKind::Connection) {
        closeSession(*t);
        t->state->setConnectionLost(true);
        emit sessionsChanged();
    }
    t->state->messages()->append(
        { QStringLiteral("error"), kindText(error.kind), error.message, error.detail, 0, 0 });
    announce(tabId, error.message, true);
}

int QueryController::pendingStatements(const QString &tabId)
{
    Tab *t = find(tabId);
    return t != nullptr && t->state->transactionOpen() ? t->state->pendingStatements() : 0;
}

int QueryController::pendingStatementsTotal() const
{
    int total = 0;
    for (const auto &entry : m_tabStates)
        if (entry.second->state->transactionOpen())
            total += entry.second->state->pendingStatements();
    return total;
}

void QueryController::announce(const QString &tabId, const QString &text, bool assertive)
{
    const bool isCurrent = m_tabs && m_tabs->idOf(m_tabs->currentIndex()) == tabId;
    emit announcement(isCurrent ? text : tr("%1: %2").arg(title(tabId), text), assertive);
}

} // namespace quarry::ui
