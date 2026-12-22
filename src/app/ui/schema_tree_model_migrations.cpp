// Migrations of the schema tree (H12 phase B): the "Migrations" folder of each database and its
// groups, kept in step with the feed. Split from schema_tree_model.cpp.
#include "schema_tree_model.h"
#include "schema_tree_model_nodes.h"

#include <QSet>

#include <algorithm>
#include <utility>

namespace quarry::ui {

// ---- migrations (H12 phase B) ------------------------------------------------------------------

// A line of text where children would be ("Not read yet", or "(empty)" with a better word).
std::unique_ptr<SchemaTreeModel::Node> SchemaTreeModel::makeNote(const QString &text)
{
    auto n = std::make_unique<Node>();
    n->type = Node::Type::Empty;
    n->name = text;
    return n;
}

// SQLite's "main", or the database the profile fixes: its settings are stored with database "".
bool SchemaTreeModel::isOwnDatabase(const Node *root, const QString &database) const
{
    const auto profile = m_list->profile(root->conn->id);
    if (!profile)
        return false;
    if (profile->providerId == QLatin1String("sqlite"))
        return database == QLatin1String("main");
    const QString fixed = profile->values.value(QStringLiteral("database")).toString().trimmed();
    return !fixed.isEmpty() && fixed == database;
}

// The feed the Tables folder of `database` shows: the one of that database, else (for the
// connection's own database) the one stored with an empty database. `key` is the one found.
const MigrationFeed *SchemaTreeModel::feedFor(const Node *root, const QString &database,
                                              QString *key) const
{
    const auto byDb = m_feeds.constFind(root->conn->id);
    if (byDb == m_feeds.constEnd())
        return nullptr;
    if (const auto it = byDb->constFind(database); it != byDb->constEnd()) {
        *key = database;
        return &*it;
    }
    if (isOwnDatabase(root, database))
        if (const auto it = byDb->constFind(QString()); it != byDb->constEnd()) {
            key->clear();
            return &*it;
        }
    return nullptr;
}

namespace {
MigrationState stateOfGroup(int group, int pending, int applied)
{
    return group == pending ? MigrationState::Pending
        : group == applied  ? MigrationState::Applied
                            : MigrationState::Orphan;
}
} // namespace

std::vector<std::unique_ptr<SchemaTreeModel::Node>>
SchemaTreeModel::groupChildren(Flavor group, const QStringList &groupParts,
                               const MigrationFeed &feed) const
{
    const MigrationState wanted
        = stateOfGroup(static_cast<int>(group), static_cast<int>(Flavor::MigrationsPending),
                       static_cast<int>(Flavor::MigrationsApplied));
    std::vector<std::unique_ptr<Node>> out;
    for (const MigrationEntry &e : feed.report.entries) {
        if (e.state != wanted)
            continue;
        auto leaf = std::make_unique<Node>();
        leaf->kind = ObjectKind::Folder;
        leaf->flavor = Flavor::Migration;
        leaf->name = e.name;
        leaf->migState = e.state;
        leaf->batch = e.batch.value_or(-1);
        if (e.batch)
            leaf->detail = tr("batch %1").arg(*e.batch);
        leaf->path = ObjectPath { groupParts + QStringList { e.name }, ObjectKind::Folder };
        out.push_back(std::move(leaf));
    }
    if (out.empty()) {
        out.push_back(makeNote(group == Flavor::MigrationsPending ? tr("Nothing pending")
                                   : feed.report.tableMissing
                                   ? tr("Migrations table not found: everything is pending")
                                   : tr("Nothing applied yet")));
    }
    return out;
}

std::vector<std::unique_ptr<SchemaTreeModel::Node>>
SchemaTreeModel::migrationChildren(const Node *folder, const MigrationFeed &feed) const
{
    std::vector<std::unique_ptr<Node>> out;
    switch (feed.state) {
    case MigrationFeed::State::Ready:
        break;
    case MigrationFeed::State::Reading:
        out.push_back(makeNote(tr("Reading…")));
        return out;
    case MigrationFeed::State::Failed:
        out.push_back(makeNote(feed.message.isEmpty() ? tr("The migrations could not be read.")
                                                      : feed.message));
        return out;
    default: // NotRead (Unconfigured never gets here)
        out.push_back(makeNote(tr("Not read yet: connect to compare with the migrations table")));
        return out;
    }
    struct Group
    {
        Flavor flavor;
        QString name;
        QString key;
        MigrationState state;
    };
    const Group groups[] = {
        { Flavor::MigrationsPending, tr("Pending"), QStringLiteral("Pending"),
          MigrationState::Pending },
        { Flavor::MigrationsApplied, tr("Applied"), QStringLiteral("Applied"),
          MigrationState::Applied },
        { Flavor::MigrationsOrphans, tr("Orphans"), QStringLiteral("Orphans"),
          MigrationState::Orphan },
    };
    for (const Group &g : groups) {
        if (g.state == MigrationState::Orphan && feed.report.orphans == 0)
            continue;
        auto f = makeFolder(g.flavor, g.name, folder->path.parts + QStringList { g.key });
        std::vector<std::unique_ptr<Node>> kids = groupChildren(g.flavor, f->path.parts, feed);
        f->detail = QString::number(std::ranges::count_if(
            feed.report.entries, [&](const MigrationEntry &e) { return e.state == g.state; }));
        for (size_t i = 0; i < kids.size(); ++i) {
            kids[i]->parent = f.get();
            kids[i]->row = static_cast<int>(i);
        }
        f->children = std::move(kids);
        f->state = Loaded;
        out.push_back(std::move(f));
    }
    return out;
}

std::unique_ptr<SchemaTreeModel::Node>
SchemaTreeModel::makeMigrationsNode(const QStringList &baseParts, const MigrationFeed &feed,
                                    const QString &key) const
{
    auto m = makeFolder(Flavor::Migrations, tr("Migrations"),
                        baseParts + QStringList { QStringLiteral("Migrations") });
    m->scopeDb = key;
    auto kids = migrationChildren(m.get(), feed);
    for (size_t i = 0; i < kids.size(); ++i) {
        kids[i]->parent = m.get();
        kids[i]->row = static_cast<int>(i);
    }
    m->children = std::move(kids);
    m->state = Loaded;
    if (feed.state == MigrationFeed::State::Ready)
        m->detail = QString::number(feed.report.entries.size());
    return m;
}

// Puts `child` as the sibling right behind `before` (a child of the same parent).
void SchemaTreeModel::insertAfter(Node *before, std::unique_ptr<Node> child)
{
    Node *parent = before->parent;
    const bool live = attached(rootOf(parent));
    // Not before->row: while a search is active, row is the place among the visible ones.
    const int at = 1
        + static_cast<int>(std::ranges::find_if(parent->children,
                                                [&](const auto &c) { return c.get() == before; })
                           - parent->children.begin());
    const auto place = [&] {
        child->parent = parent;
        parent->children.insert(parent->children.begin() + at, std::move(child));
        if (m_filter.active) // the search places it
            parent->children[static_cast<size_t>(at)]->hidden = true;
        else
            for (size_t i = 0; i < parent->children.size(); ++i)
                parent->children[i]->row = static_cast<int>(i);
    };
    if (live && m_filter.active) {
        place();
        applyFilter();
        emit filterChanged();
        return;
    }
    if (live)
        beginInsertRows(indexFor(parent), at, at);
    place();
    if (live) {
        endInsertRows();
        const QModelIndex p = indexFor(parent); // the set is one more for everyone
        emit dataChanged(index(0, 0, p), index(static_cast<int>(parent->children.size()) - 1, 0, p),
                         { PositionRole, SetSizeRole });
    }
}

void SchemaTreeModel::removeChild(Node *child)
{
    Node *parent = child->parent;
    const bool live = attached(rootOf(parent));
    const auto pos = static_cast<int>(
        std::ranges::find_if(parent->children, [&](const auto &c) { return c.get() == child; })
        - parent->children.begin());
    const auto drop = [&] {
        parent->children.erase(parent->children.begin() + pos);
        if (!m_filter.active)
            for (size_t i = 0; i < parent->children.size(); ++i)
                parent->children[i]->row = static_cast<int>(i);
    };
    if (live && m_filter.active) {
        if (const auto it = std::ranges::find(parent->shown, child); it != parent->shown.end()) {
            const bool visible = indexFor(parent).isValid();
            const auto row = static_cast<int>(it - parent->shown.begin());
            if (visible)
                beginRemoveRows(indexFor(parent), row, row);
            parent->shown.erase(it);
            for (size_t i = 0; i < parent->shown.size(); ++i)
                parent->shown[i]->row = static_cast<int>(i);
            if (visible)
                endRemoveRows();
        }
        drop();
        if (parent->children.empty()) {
            auto none = makeNote(tr("(empty)"));
            none->parent = parent;
            none->hidden = true;
            parent->children.push_back(std::move(none));
        }
        applyFilter();
        emit filterChanged();
        return;
    }
    if (live)
        beginRemoveRows(indexFor(parent), pos, pos);
    drop();
    if (live)
        endRemoveRows();
    if (parent->children.empty()) { // a Tables folder without tables says so
        auto none = makeNote(tr("(empty)"));
        none->parent = parent;
        if (live)
            beginInsertRows(indexFor(parent), 0, 0);
        parent->children.push_back(std::move(none));
        if (live)
            endInsertRows();
    } else if (live) {
        const QModelIndex p = indexFor(parent);
        emit dataChanged(index(0, 0, p), index(static_cast<int>(parent->children.size()) - 1, 0, p),
                         { PositionRole, SetSizeRole });
    }
}

namespace {
// What a node shows, to tell whether it changed.
template<typename N> QStringList signatures(const std::vector<std::unique_ptr<N>> &nodes)
{
    QStringList out;
    for (const auto &n : nodes)
        out.append(n->name + QLatin1Char('\x1f') + n->detail);
    return out;
}
} // namespace

// The leaves of a group that stays on screen: the ones that left are removed, the new ones inserted
// and the others kept (so the current row and the view's state survive), all in report order.
void SchemaTreeModel::mergeLeaves(Node *group, std::vector<std::unique_ptr<Node>> fresh)
{
    const QModelIndex gi = indexFor(group);
    QSet<QString> wanted;
    for (const auto &f : fresh)
        wanted.insert(f->name);
    const auto renumber = [&] {
        for (size_t i = 0; i < group->children.size(); ++i)
            group->children[i]->row = static_cast<int>(i);
    };
    for (int i = static_cast<int>(group->children.size()) - 1; i >= 0; --i) {
        if (wanted.contains(group->children[static_cast<size_t>(i)]->name))
            continue;
        beginRemoveRows(gi, i, i);
        group->children.erase(group->children.begin() + i);
        renumber();
        endRemoveRows();
    }
    // What is left is in the order of `fresh`, so each new leaf goes in at its own place.
    for (size_t i = 0; i < fresh.size(); ++i) {
        if (i < group->children.size() && group->children[i]->name == fresh[i]->name) {
            Node &old = *group->children[i];
            if (old.detail != fresh[i]->detail || old.migState != fresh[i]->migState) {
                old.detail = fresh[i]->detail;
                old.migState = fresh[i]->migState;
                old.batch = fresh[i]->batch;
                const QModelIndex at = index(static_cast<int>(i), 0, gi);
                emit dataChanged(at, at, { DetailRole, MigrationStateRole, BatchRole });
            }
            continue;
        }
        beginInsertRows(gi, static_cast<int>(i), static_cast<int>(i));
        fresh[i]->parent = group;
        group->children.insert(group->children.begin() + static_cast<std::ptrdiff_t>(i),
                               std::move(fresh[i]));
        renumber();
        endInsertRows();
    }
    if (!group->children.empty())
        emit dataChanged(index(0, 0, gi),
                         index(static_cast<int>(group->children.size()) - 1, 0, gi),
                         { PositionRole, SetSizeRole });
}

// The leaves of one group changed: replaced only when something in them did.
void SchemaTreeModel::syncGroup(Node *group, const MigrationFeed &feed)
{
    auto fresh = groupChildren(group->flavor, group->path.parts, feed);
    const MigrationState state
        = stateOfGroup(static_cast<int>(group->flavor), static_cast<int>(Flavor::MigrationsPending),
                       static_cast<int>(Flavor::MigrationsApplied));
    const QString count = QString::number(std::ranges::count_if(
        feed.report.entries, [&](const MigrationEntry &e) { return e.state == state; }));
    if (signatures(fresh) != signatures(group->children)) {
        const auto leaves = [](const auto &nodes) {
            return !nodes.empty() && std::ranges::all_of(nodes, [](const auto &n) {
                return n->flavor == Flavor::Migration;
            });
        };
        if (!m_filter.active && attached(rootOf(group)) && leaves(fresh) && leaves(group->children))
            mergeLeaves(group, std::move(fresh));
        else
            setChildren(group, std::move(fresh));
    }
    if (group->detail != count) {
        group->detail = count;
        if (attached(rootOf(group)))
            if (const QModelIndex i = indexFor(group); i.isValid())
                emit dataChanged(i, i, { DetailRole });
    }
}

void SchemaTreeModel::refreshMigrations(Node *folder, const MigrationFeed &feed)
{
    std::vector<Flavor> shape;
    if (feed.state == MigrationFeed::State::Ready) {
        shape = { Flavor::MigrationsPending, Flavor::MigrationsApplied };
        if (feed.report.orphans > 0)
            shape.push_back(Flavor::MigrationsOrphans);
    }
    bool same = !shape.empty() && shape.size() == folder->children.size();
    for (size_t i = 0; same && i < shape.size(); ++i)
        same = folder->children[i]->flavor == shape[i];
    if (same) {
        for (const auto &g : folder->children)
            syncGroup(g.get(), feed);
    } else {
        setChildren(folder, migrationChildren(folder, feed));
    }
    const QString count = feed.state == MigrationFeed::State::Ready
        ? QString::number(feed.report.entries.size())
        : QString();
    if (folder->detail != count) {
        folder->detail = count;
        if (attached(rootOf(folder)))
            if (const QModelIndex i = indexFor(folder); i.isValid())
                emit dataChanged(i, i, { DetailRole });
    }
}

// Gives every Tables folder under `container` the Migrations folder its database calls for (or
// none): inserted, refreshed when it shows `changedKey`'s feed or another one now, or removed.
void SchemaTreeModel::syncMigrations(Node *root, Node *container, const QString &changedKey)
{
    for (size_t i = 0; i < container->children.size(); ++i) {
        Node *c = container->children[i].get();
        if (c->type != Node::Type::Object)
            continue;
        if (c->kind == ObjectKind::Folder && c->flavor == Flavor::Tables) {
            Node *next = i + 1 < container->children.size()
                    && container->children[i + 1]->type == Node::Type::Object
                    && container->children[i + 1]->flavor == Flavor::Migrations
                ? container->children[i + 1].get()
                : nullptr;
            QString key;
            const MigrationFeed *feed = feedFor(root, c->path.parts.value(0), &key);
            if (feed == nullptr) {
                if (next != nullptr)
                    removeChild(next);
            } else if (next != nullptr) {
                if (key == changedKey || next->scopeDb != key) {
                    next->scopeDb = key;
                    refreshMigrations(next, *feed);
                }
            } else {
                insertAfter(
                    c,
                    makeMigrationsNode(c->path.parts.mid(0, c->path.parts.size() - 1), *feed, key));
            }
            continue;
        }
        const bool inner = c->kind == ObjectKind::Database || c->kind == ObjectKind::Schema
            || (c->kind == ObjectKind::Folder && c->flavor == Flavor::Databases);
        if (inner)
            syncMigrations(root, c, changedKey);
    }
}

void SchemaTreeModel::setMigrations(const QString &connectionId, const QString &database,
                                    const MigrationFeed &feed)
{
    const QUuid id = QUuid::fromString(connectionId);
    if (id.isNull())
        return;
    if (feed.state != MigrationFeed::State::Unconfigured) {
        m_feeds[id].insert(database, feed);
    } else if (const auto it = m_feeds.find(id); it != m_feeds.end()) {
        it->remove(database);
        if (it->isEmpty())
            m_feeds.erase(it);
    }
    if (Node *root = rootById(id))
        syncMigrations(root, root, database);
}

} // namespace quarry::ui
