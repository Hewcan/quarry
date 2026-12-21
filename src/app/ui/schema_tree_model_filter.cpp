// Search of the schema tree: the filter over names, its debounce and retry, and the keys that
// let the view restore its expansion. Split from schema_tree_model.cpp.
#include "schema_tree_model.h"
#include "schema_tree_model_nodes.h"

#include <QTimer>

#include <algorithm>
#include <utility>

namespace quarry::ui {

namespace {

// ASCII is by far the common case and Qt compares it case-insensitively without allocating.
bool isAscii(QStringView s)
{
    return std::ranges::all_of(s, [](QChar c) { return c.unicode() < 0x80; });
}

// Lower case without accents, so "cafe" finds "Café". shortcut: only what Unicode decomposes
// (no "ß" -> "ss", no "ø" -> "o"); the search is a convenience, not a collation.
QString fold(const QString &s)
{
    QString d = s.normalized(QString::NormalizationForm_D);
    d.removeIf([](QChar c) { return c.category() == QChar::Mark_NonSpacing; });
    return d.toCaseFolded();
}

bool containsFolded(const QString &haystack, const QString &foldedNeedle, bool needleAscii)
{
    if (needleAscii && isAscii(haystack))
        return haystack.contains(foldedNeedle, Qt::CaseInsensitive);
    return fold(haystack).contains(foldedNeedle);
}

} // namespace

struct SchemaTreeModel::FilterCtx
{
    QString needle; // folded
    bool ascii = true;
    int scope = Everything;
    int count = 0;
    bool incomplete = false;
};

// ---- search ------------------------------------------------------------------------------------

// A request is in flight or about to be sent: the tree is about to change under a new search.
bool SchemaTreeModel::busy() const
{
    return !m_requests.isEmpty() || m_drainQueued;
}

void SchemaTreeModel::setFilter(const QString &text, int scope)
{
    const QString t = text.simplified();
    if (t == m_filter.wantedText && scope == m_filter.wantedScope)
        return;
    m_filter.wantedText = t;
    m_filter.wantedScope = scope;
    if (t == m_filter.text && scope == m_filter.scope) { // back to what is shown
        m_filterTimer->stop();
        if (std::exchange(m_filter.pending, false))
            emit filterChanged();
        return;
    }
    if (busy()) {
        if (!std::exchange(m_filter.pending, true))
            emit filterChanged();
        m_filterTimer->start();
        return;
    }
    m_filterTimer->stop();
    commitFilter(t, scope);
}

void SchemaTreeModel::retryFilter()
{
    if (!m_filter.pending)
        return;
    if (busy()) {
        m_filterTimer->start();
        return;
    }
    commitFilter(m_filter.wantedText, m_filter.wantedScope);
}

void SchemaTreeModel::clearFilter()
{
    m_filter.wantedText.clear();
    m_filterTimer->stop();
    if (m_filter.active)
        commitFilter({}, m_filter.scope);
    else if (std::exchange(m_filter.pending, false))
        emit filterChanged();
}

void SchemaTreeModel::commitFilter(const QString &text, int scope)
{
    const bool wasActive = m_filter.active;
    const bool pending = std::exchange(m_filter.pending, false);
    const bool nowActive = !text.isEmpty();
    m_filter.wantedText = text;
    m_filter.wantedScope = scope;
    if (!wasActive && !nowActive) {
        m_filter.text = text;
        m_filter.scope = scope;
        if (pending)
            emit filterChanged();
        return;
    }
    // The state changes inside the reset, so a view that hears of it still sees the old one.
    beginResetModel();
    m_filter.text = text;
    m_filter.folded = fold(text);
    m_filter.scope = scope;
    m_filter.active = nowActive;
    if (nowActive) {
        applyFilter();
    } else {
        for (auto *list : { &m_roots, &m_parked })
            for (auto &r : *list)
                restoreRows(r.get());
        for (size_t i = 0; i < m_roots.size(); ++i)
            m_roots[i]->row = static_cast<int>(i);
        m_shownRoots.clear();
        m_filter.count = 0;
        m_filter.incomplete = false;
    }
    endResetModel();
    emit filterChanged();
}

void SchemaTreeModel::restoreRows(Node *n)
{
    n->shown.clear();
    n->hidden = false;
    for (size_t i = 0; i < n->children.size(); ++i) {
        n->children[i]->row = static_cast<int>(i);
        restoreRows(n->children[i].get());
    }
}

// The whole pass is one walk over the nodes already in memory: nothing is allocated per node but
// the lists of visible children, and nothing is loaded.
void SchemaTreeModel::applyFilter()
{
    FilterCtx ctx;
    ctx.needle = m_filter.folded;
    ctx.ascii = isAscii(ctx.needle);
    ctx.scope = m_filter.scope;
    m_shownRoots.clear();
    for (auto &r : m_roots) {
        if (filterWalk(r.get(), ctx, false)) {
            r->row = static_cast<int>(m_shownRoots.size());
            m_shownRoots.push_back(r.get());
        }
    }
    m_filter.count = ctx.count;
    m_filter.incomplete = ctx.incomplete;
}

bool SchemaTreeModel::matches(const Node *n, const FilterCtx &ctx) const
{
    const auto named = [&](const QString &s) { return containsFolded(s, ctx.needle, ctx.ascii); };
    if (n->type == Node::Type::Connection) {
        if (ctx.scope != Everything && ctx.scope != Connections)
            return false;
        // The file or the database as well: that is what the connection is known by.
        return named(rootData(n, NameRole).toString())
            || named(rootData(n, SummaryRole).toString());
    }
    if (n->type != Node::Type::Object)
        return false;
    switch (ctx.scope) {
    case Everything:
        return named(n->name);
    case Databases:
        return n->kind == ObjectKind::Database && named(n->name);
    case Tables:
        return (n->kind == ObjectKind::Table || n->kind == ObjectKind::Index) && named(n->name);
    case Views:
        return (n->kind == ObjectKind::View || n->kind == ObjectKind::MaterializedView)
            && named(n->name);
    case Users:
        return n->kind == ObjectKind::User && named(n->name);
    case Migrations:
        return n->flavor >= Flavor::Migrations && named(n->name);
    default: // Connections: connections only.
        return false;
    }
}

bool SchemaTreeModel::filterWalk(Node *n, FilterCtx &ctx, bool forced)
{
    n->shown.clear();
    n->hidden = false;
    const bool self = !forced && matches(n, ctx);
    n->matched = self;
    if (self)
        ++ctx.count;
    if (!forced && !ctx.incomplete && n->state == Idle && ctx.scope != Connections) {
        // Something the search could not look into: a connection not opened, a folder not expanded.
        // The migrations are inside the connections whose migrations are configured, next to
        // Tables.
        const bool all = ctx.scope == Everything;
        const bool mig = ctx.scope == Migrations && m_feeds.contains(rootOf(n)->conn->id);
        bool relevant = n->type == Node::Type::Connection && (ctx.scope != Migrations || mig);
        if (n->type == Node::Type::Object && n->hasChildren) {
            if (n->kind == ObjectKind::Database || n->kind == ObjectKind::Schema) {
                relevant = all || ctx.scope == Tables || ctx.scope == Views || mig;
            } else if (n->kind == ObjectKind::Folder) {
                switch (n->flavor) {
                case Flavor::Tables: // the Migrations folder is next to Tables, not in it
                case Flavor::Indexes:
                    relevant = all || ctx.scope == Tables;
                    break;
                case Flavor::Views:
                    relevant = all || ctx.scope == Views;
                    break;
                case Flavor::Users:
                    relevant = all || ctx.scope == Users;
                    break;
                default:
                    break;
                }
            }
        }
        if (relevant)
            ctx.incomplete = true;
    }
    // A connection that matches in "connections" shows everything under it, collapsed.
    const bool whole = forced || (self && ctx.scope == Connections);
    if (ctx.scope != Connections || whole) {
        for (auto &c : n->children) {
            if (filterWalk(c.get(), ctx, whole)) {
                c->row = static_cast<int>(n->shown.size());
                n->shown.push_back(c.get());
            }
        }
    }
    n->hidden = !(forced || self || !n->shown.empty());
    return !n->hidden;
}

// What a folded node hides: the results in the part of the tree that the search shows.
int SchemaTreeModel::matchesBelow(const Node *n)
{
    int count = 0;
    for (const Node *c : n->shown)
        count += (c->matched ? 1 : 0) + matchesBelow(c);
    return count;
}

QVariantList SchemaTreeModel::filterExpansion() const
{
    QVariantList out;
    if (!m_filter.active || m_filter.scope == Connections)
        return out;
    const auto collect = [&](const auto &self, const Node *n) -> void {
        for (const Node *c : n->shown)
            if (!c->shown.empty()) {
                out.append(QVariant::fromValue(createIndex(c->row, 0, const_cast<Node *>(c))));
                self(self, c);
            }
    };
    for (const Node *r : m_shownRoots)
        if (!r->shown.empty()) {
            out.append(QVariant::fromValue(createIndex(r->row, 0, const_cast<Node *>(r))));
            collect(collect, r);
        }
    return out;
}

namespace {
// Generic over the node type, which is private to the model.
template<typename N> QString keyPart(const N *n)
{
    if (n->conn != nullptr)
        return QLatin1Char('c') + toId(n->conn->id);
    return QString::number(static_cast<int>(n->type)) + QLatin1Char('.')
        + QString::number(static_cast<int>(n->kind)) + QLatin1Char('.')
        + QString::number(static_cast<int>(n->flavor)) + QLatin1Char('.')
        + n->path.parts.join(QLatin1Char('\x1e')) + QLatin1Char('|') + n->name;
}
} // namespace

QString SchemaTreeModel::keyOf(const QModelIndex &index) const
{
    if (!index.isValid() || index.model() != this)
        return {};
    QStringList parts;
    for (const Node *n = node(index); n != nullptr; n = n->parent)
        parts.prepend(keyPart(n));
    return parts.join(QLatin1Char('\x1f'));
}

QVariantList SchemaTreeModel::indexesOfKeys(const QStringList &keys) const
{
    const QSet<QString> wanted(keys.begin(), keys.end());
    QVariantList out;
    const auto visit = [&](const auto &self, const Node *parent, const QString &prefix) -> void {
        const int count = visibleCount(parent);
        for (int r = 0; r < count; ++r) {
            const Node *c = visibleAt(parent, r);
            const QString key
                = prefix.isEmpty() ? keyPart(c) : prefix + QLatin1Char('\x1f') + keyPart(c);
            if (!wanted.contains(key))
                continue;
            out.append(QVariant::fromValue(createIndex(c->row, 0, const_cast<Node *>(c))));
            self(self, c, key);
        }
    };
    visit(visit, nullptr, QString());
    return out;
}

QModelIndex SchemaTreeModel::firstMatch() const
{
    if (!m_filter.active)
        return {};
    const auto find = [&](const auto &self, const Node *n) -> const Node * {
        if (n->matched)
            return n;
        for (const Node *c : n->shown)
            if (const Node *found = self(self, c))
                return found;
        return nullptr;
    };
    for (const Node *r : m_shownRoots)
        if (const Node *found = find(find, r))
            return createIndex(found->row, 0, const_cast<Node *>(found));
    return {};
}

QVariantList SchemaTreeModel::ancestorsOf(const QModelIndex &index) const
{
    QVariantList out;
    if (!index.isValid() || index.model() != this)
        return out;
    for (const Node *p = node(index)->parent; p != nullptr; p = p->parent)
        out.prepend(QVariant::fromValue(indexFor(p)));
    return out;
}

} // namespace quarry::ui
