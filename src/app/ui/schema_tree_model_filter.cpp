// Search of the schema tree: the filter over names, the rows it removes and inserts, and the keys
// that let the view restore its expansion. Split from schema_tree_model.cpp.
#include "schema_tree_model.h"
#include "schema_tree_model_nodes.h"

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

// ---- search ------------------------------------------------------------------------------------

void SchemaTreeModel::setFilter(const QString &text, int scope)
{
    const QString t = text.simplified();
    if (t != m_filter.text || scope != m_filter.scope)
        commitFilter(t, scope);
}

void SchemaTreeModel::clearFilter()
{
    if (m_filter.active)
        commitFilter({}, m_filter.scope);
}

// The model is never reset here: only the rows that leave or join the search are signalled, so the
// view keeps what it had open and nothing blinks.
void SchemaTreeModel::commitFilter(const QString &text, int scope)
{
    const bool wasActive = m_filter.active;
    const bool nowActive = !text.isEmpty();
    m_filter.text = text;
    m_filter.scope = scope;
    if (!wasActive && !nowActive)
        return;
    if (!wasActive) { // same visible rows, now read from the lists of the search
        for (auto &r : m_roots)
            showAll(r.get());
        m_filter.active = true;
    }
    if (nowActive) {
        m_filter.folded = fold(text);
        applyFilter();
    } else {
        for (auto *list : { &m_groups, &m_roots })
            for (auto &n : *list)
                wantAll(n.get());
        arrangeTop();
        syncRows(nullptr);
        m_filter.active = false;
        for (auto *list : { &m_roots, &m_parked })
            for (auto &r : *list)
                restoreRows(r.get());
        m_filter.count = 0;
        m_filter.incomplete = false;
    }
    emit filterChanged();
}

void SchemaTreeModel::restoreRows(Node *n)
{
    n->shown.clear();
    n->next.clear();
    n->hidden = false;
    for (size_t i = 0; i < n->children.size(); ++i) {
        n->children[i]->row = static_cast<int>(i);
        restoreRows(n->children[i].get());
    }
}

void SchemaTreeModel::showAll(Node *n)
{
    n->hidden = false;
    n->shown.clear();
    for (auto &c : n->children) {
        showAll(c.get());
        n->shown.push_back(c.get());
    }
}

void SchemaTreeModel::wantAll(Node *n)
{
    n->keep = true;
    n->matched = false;
    n->next.clear();
    for (auto &c : n->children) {
        wantAll(c.get());
        n->next.push_back(c.get());
    }
}

// Fills `keep` and `next` with what the search wants to show; signals nothing. The connections
// and their folders stay in the tree whatever is searched, except in a search for connections: then
// a folder stays when it matches, with all its connections, or when one of them does.
void SchemaTreeModel::computeFilter(FilterCtx &ctx)
{
    ctx.needle = m_filter.folded;
    ctx.ascii = isAscii(ctx.needle);
    ctx.scope = m_filter.scope;
    for (auto &g : m_groups) {
        g->matched = matches(g.get(), ctx);
        g->keep = g->matched || ctx.scope != Connections;
        ctx.count += g->matched ? 1 : 0;
    }
    for (auto &r : m_roots) {
        r->keep = filterWalk(r.get(), ctx, false) || ctx.scope != Connections;
        if (r->parent == nullptr)
            continue;
        if (!r->keep && r->parent->matched)
            r->keep = filterWalk(r.get(), ctx, true);
        r->parent->keep = r->parent->keep || r->keep;
    }
    arrangeTop();
    m_filter.count = ctx.count;
    m_filter.incomplete = ctx.incomplete;
}

void SchemaTreeModel::applyFilter()
{
    FilterCtx ctx;
    computeFilter(ctx);
    syncRows(nullptr);
    // shortcut: one request per unloaded database and folder of the open connections, queued on
    // their session; ask the provider for all names at once if big servers make it slow.
    for (Node *n : ctx.unloaded) {
        if (n->state != Idle)
            continue;
        n->silent = true;
        defer(n);
    }
}

// Brings the node, hidden until now, to its wanted state.
void SchemaTreeModel::commitRows(Node *n)
{
    n->hidden = false;
    n->shown = n->next;
    for (auto &c : n->children) {
        c->hidden = true;
        c->shown.clear();
    }
    for (size_t i = 0; i < n->shown.size(); ++i) {
        n->shown[i]->row = static_cast<int>(i);
        commitRows(n->shown[i]);
    }
}

// Turns the visible children of `parent` (null = the connections) into the wanted ones. Both lists
// follow the order of the real children.
// shortcut: each run of rows that leaves renumbers what follows; fine up to tens of thousands.
void SchemaTreeModel::syncRows(Node *parent)
{
    std::vector<Node *> &list = parent != nullptr ? parent->shown : m_shownRoots;
    const std::vector<Node *> &want = parent != nullptr ? parent->next : m_nextRoots;
    const QModelIndex at = parent != nullptr ? indexFor(parent) : QModelIndex();
    const auto renumber = [&list](size_t from) {
        for (size_t i = from; i < list.size(); ++i)
            list[i]->row = static_cast<int>(i);
    };

    for (size_t end = list.size(); end > 0;) {
        if (list[end - 1]->keep) {
            --end;
            continue;
        }
        size_t begin = end - 1;
        while (begin > 0 && !list[begin - 1]->keep)
            --begin;
        beginRemoveRows(at, static_cast<int>(begin), static_cast<int>(end - 1));
        for (size_t i = begin; i < end; ++i) {
            list[i]->hidden = true;
            // A folder does not own its connections: left in `shown`, they would pass for rows.
            if (list[i]->type == Node::Type::Group) {
                for (Node *n : list[i]->shown)
                    n->hidden = true;
                list[i]->shown.clear();
            }
        }
        list.erase(list.begin() + static_cast<std::ptrdiff_t>(begin),
                   list.begin() + static_cast<std::ptrdiff_t>(end));
        renumber(begin);
        endRemoveRows();
        end = begin;
    }

    const std::vector<Node *> kept = list;
    for (size_t i = 0; i < want.size();) {
        if (i < list.size() && list[i] == want[i]) {
            ++i;
            continue;
        }
        size_t end = i + 1;
        while (end < want.size() && want[end]->hidden)
            ++end;
        beginInsertRows(at, static_cast<int>(i), static_cast<int>(end - 1));
        for (size_t k = i; k < end; ++k)
            commitRows(want[k]);
        list.insert(list.begin() + static_cast<std::ptrdiff_t>(i),
                    want.begin() + static_cast<std::ptrdiff_t>(i),
                    want.begin() + static_cast<std::ptrdiff_t>(end));
        renumber(i);
        endInsertRows();
        i = end;
    }

    for (Node *n : kept)
        syncRows(n);
    if (!kept.empty())
        emit dataChanged(index(0, 0, at), index(static_cast<int>(list.size()) - 1, 0, at),
                         { PositionRole, SetSizeRole, FilterMatchesRole, DetailRole });
}

bool SchemaTreeModel::matches(const Node *n, const FilterCtx &ctx) const
{
    const auto named = [&](const QString &s) { return containsFolded(s, ctx.needle, ctx.ascii); };
    if (n->type == Node::Type::Group)
        return (ctx.scope == Everything || ctx.scope == Connections) && named(n->name);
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
    n->next.clear();
    const bool self = !forced && matches(n, ctx);
    n->matched = self;
    if (self)
        ++ctx.count;
    if (!forced && (n->state == Idle || n->state == Loading) && ctx.scope != Connections) {
        // Something not looked into yet. An open connection loads it now; a closed one is never
        // opened by a search. The migrations are inside the connections whose migrations are
        // configured, next to Tables.
        const bool all = ctx.scope == Everything;
        const Node *root = rootOf(n);
        const bool mig = ctx.scope == Migrations && m_feeds.contains(root->conn->id);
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
                case Flavor::Sequences:
                case Flavor::Functions:
                case Flavor::Procedures:
                case Flavor::Triggers:
                    relevant = all;
                    break;
                default:
                    break;
                }
            }
        }
        if (relevant) {
            ctx.incomplete = true;
            if (n->state == Idle && n->type == Node::Type::Object && root->conn->connected
                && root->conn->session != nullptr)
                ctx.unloaded.push_back(n);
        }
    }
    // A connection that matches in "connections" shows everything under it, collapsed.
    const bool whole = forced || (self && ctx.scope == Connections);
    if (ctx.scope != Connections || whole) {
        for (auto &c : n->children) {
            c->keep = filterWalk(c.get(), ctx, whole);
            if (c->keep)
                n->next.push_back(c.get());
        }
    }
    return forced || self || !n->next.empty();
}

// What a folded node hides: the results in the part of the tree that the search shows.
int SchemaTreeModel::matchesBelow(const Node *n)
{
    int count = 0;
    for (const Node *c : n->shown)
        count += (c->matched ? 1 : 0) + matchesBelow(c);
    return count;
}

namespace {
// Generic over the node type, which is private to the model.
template<typename N> QString keyPart(const N *n)
{
    if (n->conn != nullptr)
        return QLatin1Char('c') + toId(n->conn->id);
    if (!n->folderId.isNull())
        return QLatin1Char('f') + toId(n->folderId);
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
    // A connection's key does not name its folder: it keeps it when it moves to another one.
    for (const Node *n = node(index); n != nullptr;
         n = n->type == Node::Type::Connection ? nullptr : n->parent)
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
            const bool top = prefix.isEmpty() || c->type == Node::Type::Connection;
            const QString key = top ? keyPart(c) : prefix + QLatin1Char('\x1f') + keyPart(c);
            const bool found = wanted.contains(key);
            if (found)
                out.append(QVariant::fromValue(createIndex(c->row, 0, const_cast<Node *>(c))));
            // A folder is looked into anyway: the keys of its connections do not name it.
            if (found || c->type == Node::Type::Group)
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
