#include "schema_tree_model.h"

#include "migration_name.h"
#include "schema_tree_model_nodes.h"

#include <QDebug>
#include <QElapsedTimer>
#include <QSet>
#include <QTimer>

#include <algorithm>
#include <utility>

namespace quarry::ui {

namespace {

const char *kindName(ObjectKind kind)
{
    switch (kind) {
    case ObjectKind::Database:
        return "database";
    case ObjectKind::Schema:
        return "schema";
    case ObjectKind::Table:
        return "table";
    case ObjectKind::View:
        return "view";
    case ObjectKind::MaterializedView:
        return "materializedView";
    case ObjectKind::Column:
        return "column";
    case ObjectKind::Index:
        return "index";
    case ObjectKind::ForeignKey:
        return "foreignKey";
    case ObjectKind::Function:
        return "function";
    case ObjectKind::Procedure:
        return "procedure";
    case ObjectKind::Sequence:
        return "sequence";
    case ObjectKind::Trigger:
        return "trigger";
    case ObjectKind::Folder:
        return "folder";
    case ObjectKind::User:
        return "user";
    }
    return "folder";
}

} // namespace

SchemaTreeModel::SchemaTreeModel(ConnectionListModel *connections,
                                 quarry::ProviderRegistry *registry, quarry::CoreService *core,
                                 QObject *parent)
    : QAbstractItemModel(parent)
    , m_list(connections)
    , m_registry(registry)
    , m_core(core)
{
    connect(m_list, &QAbstractItemModel::rowsInserted, this,
            [this](const QModelIndex &, int first, int last) { onSourceInserted(first, last); });
    connect(m_list, &QAbstractItemModel::rowsRemoved, this,
            [this](const QModelIndex &, int first, int last) { onSourceRemoved(first, last); });
    connect(m_list, &QAbstractItemModel::dataChanged, this,
            [this](const QModelIndex &first, const QModelIndex &last) {
                onSourceChanged(first.row(), last.row());
            });
    connect(m_list, &QAbstractItemModel::modelReset, this, [this] { onSourceReset(); });
    connect(m_list, &ConnectionListModel::foldersChanged, this, &SchemaTreeModel::onFoldersChanged);
    fillRoots();
    resetTop();
}

SchemaTreeModel::~SchemaTreeModel()
{
    // Close every session first so they wind down in parallel; their destructors then wait.
    const auto closeAll = [this](std::vector<std::unique_ptr<Node>> &nodes) {
        for (auto &r : nodes)
            if (r->conn->session != nullptr) {
                r->conn->session->disconnect(this);
                r->conn->session->close();
            }
    };
    closeAll(m_roots);
    closeAll(m_parked);
}

// ---- helpers -----------------------------------------------------------------------------------

SchemaTreeModel::Node *SchemaTreeModel::node(const QModelIndex &index) const
{
    return static_cast<Node *>(index.internalPointer());
}

// The connection of the branch; a folder of connections is its own root (without `conn`).
SchemaTreeModel::Node *SchemaTreeModel::rootOf(Node *n) const
{
    while (n->conn == nullptr && n->parent != nullptr)
        n = n->parent;
    return n;
}

bool SchemaTreeModel::attached(const Node *root) const
{
    return std::ranges::any_of(m_roots, [&](const auto &r) { return r.get() == root; });
}

// Invalid for a node the search hides: its row is stale, and a signal must not point at it.
QModelIndex SchemaTreeModel::indexFor(const Node *n) const
{
    if (m_filter.active && !isShown(n))
        return {};
    return createIndex(n->row, 0, const_cast<Node *>(n));
}

void SchemaTreeModel::renumberRoots()
{
    for (size_t i = 0; i < m_roots.size(); ++i)
        m_roots[i]->sourceRow = static_cast<int>(i);
}

SchemaTreeModel::Node *SchemaTreeModel::rootById(const QUuid &id) const
{
    const auto it = std::ranges::find_if(m_roots, [&](const auto &r) { return r->conn->id == id; });
    return it == m_roots.end() ? nullptr : it->get();
}

SchemaTreeModel::Node *SchemaTreeModel::rootByToken(quint64 token) const
{
    const auto it
        = std::ranges::find_if(m_roots, [&](const auto &r) { return r->conn->token == token; });
    return it == m_roots.end() || token == 0 ? nullptr : it->get();
}

std::unique_ptr<SchemaTreeModel::Node> SchemaTreeModel::makeRoot(const QUuid &id) const
{
    auto r = std::make_unique<Node>();
    r->type = Node::Type::Connection;
    r->hasChildren = true;
    r->kind = ObjectKind::Database;
    r->path = ObjectPath { {}, ObjectKind::Database };
    r->conn = std::make_unique<ConnData>();
    r->conn->id = id;
    return r;
}

QStringList SchemaTreeModel::connectedIds() const
{
    QStringList out;
    for (const auto &r : m_roots)
        if (r->conn->connected)
            out.append(toId(r->conn->id));
    return out;
}

// ---- folders of connections --------------------------------------------------------------------

std::unique_ptr<SchemaTreeModel::Node>
SchemaTreeModel::makeGroup(const ConnectionFolder &folder) const
{
    auto g = std::make_unique<Node>();
    g->type = Node::Type::Group;
    g->state = Loaded;
    g->hidden = true; // until its row is inserted
    g->folderId = folder.id;
    g->name = folder.name;
    return g;
}

SchemaTreeModel::Node *SchemaTreeModel::groupById(const QUuid &folderId) const
{
    const auto it
        = std::ranges::find_if(m_groups, [&](const auto &g) { return g->folderId == folderId; });
    return it == m_groups.end() ? nullptr : it->get();
}

SchemaTreeModel::Node *SchemaTreeModel::groupOf(const Node *root) const
{
    const auto profile = m_list->profile(root->conn->id);
    return profile && !profile->folderId.isNull() ? groupById(profile->folderId) : nullptr;
}

std::vector<SchemaTreeModel::Node *> &SchemaTreeModel::topRows(Node *group)
{
    return group != nullptr ? group->shown : m_shownRoots;
}

namespace {
template<typename N> void numberRows(const std::vector<N *> &rows)
{
    for (size_t i = 0; i < rows.size(); ++i)
        rows[i]->row = static_cast<int>(i);
}
} // namespace

void SchemaTreeModel::takeRow(Node *n)
{
    std::vector<Node *> &rows = topRows(n->parent);
    const auto it = std::ranges::find(rows, n);
    if (it == rows.end())
        return; // hidden by the search
    const auto at = static_cast<int>(it - rows.begin());
    beginRemoveRows(n->parent != nullptr ? indexFor(n->parent) : QModelIndex(), at, at);
    n->hidden = true;
    rows.erase(it);
    numberRows(rows);
    endRemoveRows();
}

// A real move, not a removal and an insertion: the view keeps what is open under the node.
void SchemaTreeModel::moveRow(Node *n, Node *group)
{
    std::vector<Node *> &from = topRows(n->parent);
    const auto it = std::ranges::find(from, n);
    if (it == from.end() || (group != nullptr && group->hidden)) {
        takeRow(n); // one of the two ends is hidden by the search: syncTop() places it
        n->parent = group;
        return;
    }
    std::vector<Node *> &to = topRows(group);
    const auto before = [n](const Node *other) {
        const bool folder = other->type == Node::Type::Group;
        return other != n
            && (folder != (n->type == Node::Type::Group) ? folder
                                                         : other->sourceRow < n->sourceRow);
    };
    const auto old = static_cast<int>(it - from.begin());
    const auto at = static_cast<int>(std::ranges::count_if(to, before)); // without counting `n`
    const bool same = group == n->parent;
    if (same && at == old)
        return;
    const int target = same && at > old ? at + 1 : at; // Qt counts `n` where it still is
    beginMoveRows(n->parent != nullptr ? indexFor(n->parent) : QModelIndex(), old, old,
                  group != nullptr ? indexFor(group) : QModelIndex(), target);
    from.erase(it);
    to.insert(to.begin() + at, n);
    n->parent = group;
    numberRows(from);
    numberRows(to);
    endMoveRows();
}

void SchemaTreeModel::arrangeTop()
{
    m_nextRoots.clear();
    for (auto &g : m_groups) {
        g->next.clear();
        if (g->keep)
            m_nextRoots.push_back(g.get());
    }
    for (auto &r : m_roots)
        if (r->keep)
            (r->parent != nullptr ? r->parent->next : m_nextRoots).push_back(r.get());
}

void SchemaTreeModel::resetTop()
{
    for (auto &r : m_roots)
        r->parent = groupOf(r.get());
    if (m_filter.active) {
        FilterCtx ctx;
        computeFilter(ctx);
    } else {
        for (auto *nodes : { &m_groups, &m_roots })
            for (auto &n : *nodes)
                n->keep = true;
        arrangeTop();
    }
    m_shownRoots = m_nextRoots;
    numberRows(m_shownRoots);
    for (Node *n : m_shownRoots)
        commitRows(n);
}

void SchemaTreeModel::syncTop()
{
    if (m_filter.active) {
        applyFilter();
        emit filterChanged();
        return;
    }
    for (auto *nodes : { &m_groups, &m_roots })
        for (auto &n : *nodes)
            n->keep = true;
    arrangeTop();
    syncRows(nullptr);
}

void SchemaTreeModel::onFoldersChanged()
{
    const auto &folders = m_list->folderList();
    // Gone: the list has already sent its connections to the top level.
    for (auto it = m_groups.begin(); it != m_groups.end();) {
        if (m_list->folder((*it)->folderId)) {
            ++it;
            continue;
        }
        takeRow(it->get());
        it = m_groups.erase(it);
    }
    std::vector<std::unique_ptr<Node>> ordered;
    std::vector<Node *> renamed;
    for (const ConnectionFolder &folder : folders) {
        const auto known = std::ranges::find_if(
            m_groups, [&](const auto &g) { return g != nullptr && g->folderId == folder.id; });
        ordered.push_back(known != m_groups.end() ? std::move(*known) : makeGroup(folder));
        Node *g = ordered.back().get();
        g->sourceRow = static_cast<int>(ordered.size()) - 1;
        if (g->name != folder.name) {
            g->name = folder.name;
            renamed.push_back(g);
        }
    }
    m_groups = std::move(ordered);
    for (Node *g : renamed) {
        moveRow(g, nullptr);
        if (!g->hidden)
            emit dataChanged(indexFor(g), indexFor(g), { NameRole, DisplayNameRole });
    }
    syncTop();
}

// ---- mirroring the saved connections -----------------------------------------------------------

void SchemaTreeModel::fillRoots()
{
    for (int r = 0; r < m_list->rowCount(); ++r)
        m_roots.push_back(makeRoot(QUuid::fromString(
            m_list->data(m_list->index(r), ConnectionListModel::IdRole).toString())));
    renumberRoots();
    for (const ConnectionFolder &folder : m_list->folderList()) {
        m_groups.push_back(makeGroup(folder));
        m_groups.back()->sourceRow = static_cast<int>(m_groups.size()) - 1;
    }
}

void SchemaTreeModel::onSourceInserted(int first, int last)
{
    std::vector<std::unique_ptr<Node>> fresh;
    for (int r = first; r <= last; ++r) {
        const QUuid id = QUuid::fromString(
            m_list->data(m_list->index(r), ConnectionListModel::IdRole).toString());
        const auto parked
            = std::ranges::find_if(m_parked, [&](const auto &p) { return p->conn->id == id; });
        if (parked != m_parked.end()) {
            if (!(*parked)->conn->deferred.empty())
                queueDrain();
            fresh.push_back(std::move(*parked));
            m_parked.erase(parked);
        } else {
            fresh.push_back(makeRoot(id));
        }
    }
    for (auto &r : fresh) {
        r->hidden = true;
        r->parent = groupOf(r.get());
    }
    m_roots.insert(m_roots.begin() + first, std::make_move_iterator(fresh.begin()),
                   std::make_move_iterator(fresh.end()));
    renumberRoots();
    syncTop();
    emit connectedChanged();
}

void SchemaTreeModel::onSourceRemoved(int first, int last)
{
    // The list has lost these rows already: the others get their new place before any signal.
    std::vector<Node *> gone;
    for (int r = first; r <= last; ++r) {
        gone.push_back(m_roots[static_cast<size_t>(r)].get());
        gone.back()->sourceRow = -1;
        m_parked.push_back(std::move(m_roots[static_cast<size_t>(r)]));
    }
    m_roots.erase(m_roots.begin() + first, m_roots.begin() + last + 1);
    renumberRoots();
    for (Node *n : gone) {
        takeRow(n);
        n->parent = nullptr; // the folder may go before the node does
    }
    syncTop();
    emit connectedChanged();
    QTimer::singleShot(0, this, &SchemaTreeModel::flushParked);
}

void SchemaTreeModel::onSourceChanged(int first, int last)
{
    if (first < 0 || last >= static_cast<int>(m_roots.size()))
        return;
    bool moved = false;
    for (int i = first; i <= last; ++i) {
        Node *r = m_roots[static_cast<size_t>(i)].get();
        if (Node *group = groupOf(r); group != r->parent) {
            moveRow(r, group);
            moved = true;
        }
        if (const QModelIndex at = indexFor(r); at.isValid())
            emit dataChanged(at, at); // all roles: the language may have changed
    }
    if (moved || m_filter.active) // a rename can change what matches
        syncTop();
}

void SchemaTreeModel::onSourceReset()
{
    beginResetModel();
    m_requests.clear();
    for (auto *list : { &m_roots, &m_parked })
        for (auto &r : *list)
            disposeSession(*r->conn);
    m_roots.clear();
    m_parked.clear();
    m_shownRoots.clear();
    m_groups.clear();
    fillRoots();
    resetTop();
    endResetModel();
    emit connectedChanged();
    if (m_filter.active)
        emit filterChanged();
}

void SchemaTreeModel::flushParked()
{
    for (auto &r : m_parked)
        disposeSession(*r->conn);
    m_parked.clear();
}

// ---- model interface ---------------------------------------------------------------------------

QModelIndex SchemaTreeModel::index(int row, int column, const QModelIndex &parent) const
{
    if (column != 0 || row < 0)
        return {};
    const Node *p = parent.isValid() ? node(parent) : nullptr;
    const Node *n = row < visibleCount(p) ? visibleAt(p, row) : nullptr;
    return n != nullptr ? createIndex(row, 0, const_cast<Node *>(n)) : QModelIndex();
}

// The top level and the folders of connections always have their list; without a search, every
// child of any other node is visible.
int SchemaTreeModel::visibleCount(const Node *parent) const
{
    if (parent == nullptr)
        return static_cast<int>(m_shownRoots.size());
    return static_cast<int>(m_filter.active || parent->type == Node::Type::Group
                                ? parent->shown.size()
                                : parent->children.size());
}

SchemaTreeModel::Node *SchemaTreeModel::visibleAt(const Node *parent, int row) const
{
    const auto r = static_cast<size_t>(row);
    if (parent == nullptr)
        return m_shownRoots[r];
    return m_filter.active || parent->type == Node::Type::Group ? parent->shown[r]
                                                                : parent->children[r].get();
}

bool SchemaTreeModel::isShown(const Node *n) const
{
    if (!m_filter.active)
        return true;
    for (; n != nullptr; n = n->parent)
        if (n->hidden)
            return false;
    return true;
}

QModelIndex SchemaTreeModel::parent(const QModelIndex &child) const
{
    if (!child.isValid())
        return {};
    const Node *p = node(child)->parent;
    return p == nullptr ? QModelIndex() : indexFor(p);
}

int SchemaTreeModel::rowCount(const QModelIndex &parent) const
{
    return visibleCount(parent.isValid() ? node(parent) : nullptr);
}

int SchemaTreeModel::columnCount(const QModelIndex &) const
{
    return 1;
}

bool SchemaTreeModel::hasChildren(const QModelIndex &parent) const
{
    if (!parent.isValid())
        return visibleCount(nullptr) > 0;
    const Node *n = node(parent);
    if (n->type == Node::Type::Group)
        return !n->shown.empty();
    if (n->type != Node::Type::Connection && n->type != Node::Type::Object)
        return false;
    if (m_filter.active) // an unloaded node stays expandable: expanding it is how to search more
        return !n->shown.empty() || (n->state == Idle && (n->hasChildren || n->conn != nullptr));
    return n->type == Node::Type::Connection || n->hasChildren || !n->children.empty();
}

bool SchemaTreeModel::canFetchMore(const QModelIndex &parent) const
{
    if (!parent.isValid())
        return false;
    const Node *n = node(parent);
    return (n->type == Node::Type::Connection || n->type == Node::Type::Object) && n->hasChildren
        && n->state == Idle;
}

void SchemaTreeModel::fetchMore(const QModelIndex &parent)
{
    if (canFetchMore(parent))
        defer(node(parent));
}

void SchemaTreeModel::defer(Node *n)
{
    n->state
        = Loading; // silent: canFetchMore() is false from now on; the views hear of it in load()
    rootOf(n)->conn->deferred.push_back(n);
    queueDrain();
}

void SchemaTreeModel::queueDrain()
{
    if (!m_drainQueued) {
        m_drainQueued = true;
        QMetaObject::invokeMethod(this, &SchemaTreeModel::drainDeferred, Qt::QueuedConnection);
    }
}

void SchemaTreeModel::drainDeferred()
{
    m_drainQueued = false;
    std::vector<Node *> todo;
    for (auto &r : m_roots)
        todo.insert(todo.end(), std::make_move_iterator(r->conn->deferred.begin()),
                    std::make_move_iterator(r->conn->deferred.end())),
            r->conn->deferred.clear();
    for (Node *n : todo) {
        n->state = Idle; // load() sets it again, announcing it
        load(n);
    }
}

QVariant SchemaTreeModel::rootData(const Node *root, int role) const
{
    static const QHash<int, int> map {
        { NameRole, ConnectionListModel::NameRole },
        { ProviderNameRole, ConnectionListModel::ProviderNameRole },
        { SummaryRole, ConnectionListModel::SummaryRole },
        { ColorIndexRole, ConnectionListModel::ColorIndexRole },
        { ColorNameRole, ConnectionListModel::ColorNameRole },
        { ProductionRole, ConnectionListModel::ProductionRole },
        { FolderIdRole, ConnectionListModel::FolderIdRole },
    };
    if (root->sourceRow < 0) // being removed
        return {};
    return m_list->data(m_list->index(root->sourceRow), map.value(role));
}

QVariant SchemaTreeModel::data(const QModelIndex &index, int role) const
{
    if (!checkIndex(index, CheckIndexOption::IndexIsValid | CheckIndexOption::DoNotUseParent))
        return {};
    const Node *n = node(index);
    const bool isRoot = n->type == Node::Type::Connection;
    switch (role) {
    case NameRole:
        return isRoot ? rootData(n, role) : QVariant(n->name);
    case KindRole:
        switch (n->type) {
        case Node::Type::Connection:
            return QStringLiteral("connection");
        case Node::Type::Loading:
            return QStringLiteral("loading");
        case Node::Type::Error:
            return QStringLiteral("error");
        case Node::Type::Empty:
            return QStringLiteral("empty");
        case Node::Type::Group:
            return QStringLiteral("connectionFolder");
        case Node::Type::Object:
            if (n->kind == ObjectKind::Folder) {
                switch (n->flavor) {
                case Flavor::Databases:
                    return QStringLiteral("databasesFolder");
                case Flavor::Users:
                    return QStringLiteral("usersFolder");
                case Flavor::Tables:
                    return QStringLiteral("tablesFolder");
                case Flavor::Views:
                    return QStringLiteral("viewsFolder");
                case Flavor::Indexes:
                    return QStringLiteral("indexesFolder");
                case Flavor::Sequences:
                    return QStringLiteral("sequencesFolder");
                case Flavor::Functions:
                    return QStringLiteral("functionsFolder");
                case Flavor::Procedures:
                    return QStringLiteral("proceduresFolder");
                case Flavor::Triggers:
                    return QStringLiteral("triggersFolder");
                case Flavor::Other:
                    return QStringLiteral("otherFolder");
                case Flavor::Migrations:
                    return QStringLiteral("migrationsFolder");
                case Flavor::MigrationsPending:
                    return QStringLiteral("pendingFolder");
                case Flavor::MigrationsApplied:
                    return QStringLiteral("appliedFolder");
                case Flavor::MigrationsOrphans:
                    return QStringLiteral("orphansFolder");
                case Flavor::Migration:
                    return QStringLiteral("migration");
                case Flavor::Plain:
                    break;
                }
            }
            return QString::fromLatin1(kindName(n->kind));
        }
        return {};
    case DetailRole:
        return n->type == Node::Type::Group ? QString::number(n->shown.size()) : n->detail;
    case ConnectionIdRole:
        return connectionIdOf(index);
    case FolderIdRole:
        return n->type == Node::Type::Group ? QVariant(toId(n->folderId))
            : isRoot                        ? rootData(n, role)
                                            : QVariant(QString());
    case FolderCollapsedRole: {
        const auto folder = m_list->folder(n->folderId);
        return folder && folder->collapsed;
    }
    case ProviderNameRole:
    case SummaryRole:
    case ColorIndexRole:
    case ColorNameRole:
    case ProductionRole:
        return isRoot ? rootData(n, role) : QVariant();
    case ConnectedRole:
        return isRoot && n->conn->connected;
    case LoadStateRole:
        return static_cast<int>(n->state);
    case PositionRole:
        return n->row + 1;
    case SetSizeRole:
        return visibleCount(n->parent);
    case MigrationStateRole:
        if (n->flavor != Flavor::Migration || n->type != Node::Type::Object)
            return QString();
        return n->migState == MigrationState::Applied ? QStringLiteral("applied")
            : n->migState == MigrationState::Orphan   ? QStringLiteral("orphan")
                                                      : QStringLiteral("pending");
    case BatchRole:
        return n->flavor == Flavor::Migration && n->type == Node::Type::Object ? n->batch : -1;
    case DisplayNameRole:
        return n->flavor == Flavor::Migration && n->type == Node::Type::Object
            ? shortMigrationName(n->name)
            : data(index, NameRole);
    case FilterMatchesRole:
        return m_filter.active ? matchesBelow(n) : 0;
    case ConnectionColorRole: {
        const Node *top = rootOf(node(index));
        const QVariant color = top->conn != nullptr ? rootData(top, ColorIndexRole) : QVariant();
        return color.isValid() ? color.toInt() : -1;
    }
    default:
        return {};
    }
}

QHash<int, QByteArray> SchemaTreeModel::roleNames() const
{
    return {
        { NameRole, "name" },
        { KindRole, "kind" },
        { DetailRole, "detail" },
        { ConnectionIdRole, "connectionId" },
        { ProviderNameRole, "providerName" },
        { SummaryRole, "summary" },
        { ColorIndexRole, "colorIndex" },
        { ColorNameRole, "colorName" },
        { ProductionRole, "production" },
        { ConnectedRole, "connected" },
        { LoadStateRole, "loadState" },
        { PositionRole, "position" },
        { SetSizeRole, "setSize" },
        { MigrationStateRole, "migrationState" },
        { BatchRole, "batch" },
        { DisplayNameRole, "displayName" },
        { FilterMatchesRole, "filterMatches" },
        { ConnectionColorRole, "connectionColor" },
        { FolderIdRole, "folderId" },
        { FolderCollapsedRole, "folderCollapsed" },
    };
}

// ---- lookups for the UI ------------------------------------------------------------------------

QModelIndex SchemaTreeModel::indexOfConnection(const QString &connectionId) const
{
    const Node *r = rootById(QUuid::fromString(connectionId));
    return r == nullptr ? QModelIndex() : indexFor(r);
}

QModelIndex SchemaTreeModel::indexOfFolder(const QString &folderId) const
{
    const Node *g = groupById(QUuid::fromString(folderId));
    return g == nullptr ? QModelIndex() : indexFor(g);
}

QModelIndex SchemaTreeModel::connectionOf(const QModelIndex &index) const
{
    if (!index.isValid() || index.model() != this)
        return {};
    const Node *root = rootOf(node(index));
    return root->conn != nullptr ? indexFor(root) : QModelIndex();
}

QString SchemaTreeModel::connectionIdOf(const QModelIndex &index) const
{
    if (!index.isValid() || index.model() != this)
        return {};
    const Node *root = rootOf(node(index));
    return root->conn != nullptr ? toId(root->conn->id) : QString();
}

QVariantMap SchemaTreeModel::objectOf(const QModelIndex &index) const
{
    QVariantMap out { { QStringLiteral("openable"), false }, { QStringLiteral("hasDdl"), false } };
    if (!index.isValid() || index.model() != this)
        return out;
    const Node *n = node(index);
    if (n->type != Node::Type::Object)
        return out;
    const bool openable = n->kind == ObjectKind::Table || n->kind == ObjectKind::View
        || n->kind == ObjectKind::MaterializedView;
    // Under Other the provider declares no DDL for them.
    const bool hasDdl = n->parent != nullptr && n->parent->flavor >= Flavor::Sequences
        && n->parent->flavor <= Flavor::Triggers;
    if (!openable && !hasDdl)
        return out;
    out.insert(QStringLiteral("openable"), openable);
    out.insert(QStringLiteral("hasDdl"), hasDdl);
    out.insert(QStringLiteral("connectionId"), connectionIdOf(index));
    out.insert(QStringLiteral("parts"), n->path.parts);
    out.insert(QStringLiteral("kind"), QString::fromLatin1(kindName(n->kind)));
    out.insert(QStringLiteral("name"), n->path.parts.value(n->path.parts.size() - 1));
    return out;
}

QVariantMap SchemaTreeModel::migrationOf(const QModelIndex &index) const
{
    QVariantMap out { { QStringLiteral("valid"), false } };
    if (!index.isValid() || index.model() != this)
        return out;
    const Node *n = node(index);
    if (n->type != Node::Type::Object || n->flavor != Flavor::Migration)
        return out;
    out.insert(QStringLiteral("valid"), true);
    const Node *folder = n;
    while (folder != nullptr && folder->flavor != Flavor::Migrations)
        folder = folder->parent;
    out.insert(QStringLiteral("connectionId"), connectionIdOf(index));
    out.insert(QStringLiteral("database"), folder != nullptr ? folder->scopeDb : QString());
    out.insert(QStringLiteral("name"), n->name);
    out.insert(QStringLiteral("state"), data(index, MigrationStateRole));
    out.insert(QStringLiteral("batch"), n->batch);
    return out;
}

QVariantMap SchemaTreeModel::migrationScopeOf(const QModelIndex &index) const
{
    QVariantMap out { { QStringLiteral("valid"), false } };
    if (!index.isValid() || index.model() != this)
        return out;
    const Node *n = node(index);
    const Node *root = rootOf(node(index));
    if (root->conn == nullptr)
        return out;
    const auto profile = m_list->profile(root->conn->id);
    if (!profile)
        return out;
    QString database;
    QString base;
    if (n->type == Node::Type::Connection) {
        const bool fixed = profile->providerId == QLatin1String("sqlite")
            || !profile->values.value(QStringLiteral("database")).toString().trimmed().isEmpty();
        if (!fixed)
            return out; // a server without a fixed database: each of its databases has its own
    } else if (n->type == Node::Type::Object && n->kind == ObjectKind::Database) {
        base = n->path.parts.value(0);
        database = isOwnDatabase(root, base) ? QString() : base;
    } else {
        return out;
    }
    out.insert(QStringLiteral("valid"), true);
    out.insert(QStringLiteral("connectionId"), connectionIdOf(index));
    out.insert(QStringLiteral("database"), database);
    out.insert(QStringLiteral("base"), base);
    return out;
}

QString SchemaTreeModel::databaseOf(const QModelIndex &index) const
{
    if (!index.isValid() || index.model() != this)
        return {};
    const Node *root = rootOf(node(index));
    for (const Node *n = node(index); n != nullptr; n = n->parent) {
        if (n->type == Node::Type::Object && n->kind == ObjectKind::Database) {
            const QString base = n->path.parts.value(0);
            return isOwnDatabase(root, base) ? QString() : base;
        }
    }
    return {};
}

bool SchemaTreeModel::isConnected(const QString &connectionId) const
{
    const Node *r = rootById(QUuid::fromString(connectionId));
    return r != nullptr && r->conn->connected;
}

// ---- disconnecting -----------------------------------------------------------------------------

void SchemaTreeModel::dropRequests(quint64 token)
{
    for (auto it = m_requests.begin(); it != m_requests.end();)
        it = it.key().first == token ? m_requests.erase(it) : std::next(it);
}

void SchemaTreeModel::disposeSession(ConnData &c)
{
    c.deferred.clear();
    c.resume.clear();
    if (c.preflight != 0 && m_preflight != nullptr)
        m_preflight->cancel(c.preflight);
    c.preflight = 0;
    if (c.session == nullptr)
        return;
    dropRequests(c.token);
    Session *s = c.session;
    c.session = nullptr;
    c.token = 0;
    s->disconnect(this);
    connect(s, &Session::closed, s, &QObject::deleteLater);
    s->close();
}

void SchemaTreeModel::disconnectConnection(const QString &connectionId)
{
    Node *root = rootById(QUuid::fromString(connectionId));
    if (root == nullptr)
        return;
    ConnData &c = *root->conn;
    if (c.session == nullptr && c.stage == ConnData::Stage::None && root->state == Idle)
        return;
    emit collapseRequested(indexFor(root)); // the view first, so it never shows a stale branch
    disposeSession(c);
    c.stage = ConnData::Stage::None;
    setChildren(root, {});
    setState(root, Idle);
    setConnected(root, false);
    emit announcement(tr("Disconnected from %1").arg(rootData(root, NameRole).toString()), false);
}

void SchemaTreeModel::reconnect(const QString &connectionId)
{
    Node *root = rootById(QUuid::fromString(connectionId));
    if (root == nullptr)
        return;
    disconnectConnection(connectionId);
    emit metadataInvalidated(connectionId);
    emit expandRequested(indexFor(root));
    fetchMore(indexFor(root));
}

// ---- autocompletion and reveal -----------------------------------------------------------------

Session *SchemaTreeModel::metadataSession(const QString &connectionId) const
{
    const Node *r = rootById(QUuid::fromString(connectionId));
    return r != nullptr && r->conn->connected ? r->conn->session : nullptr;
}

SchemaTreeModel::Access SchemaTreeModel::ensureSession(const QString &connectionId)
{
    Node *root = rootById(QUuid::fromString(connectionId));
    if (root == nullptr)
        return Access::Unavailable;
    ConnData &c = *root->conn;
    if (c.connected && c.session != nullptr)
        return Access::Connected;
    if (c.session != nullptr || c.stage != ConnData::Stage::None || root->state == Loading)
        return Access::Opening;
    if (root->state != Idle)
        return Access::Unavailable; // Failed: retrying is the user's call, not every keystroke's
    const auto profile = m_list->profile(c.id);
    if (!profile)
        return Access::Unavailable;
    if (profile->passwordMode == PasswordMode::AskEveryTime
        && !(m_credentials.session && m_credentials.session(c.id)))
        return Access::NeedsPassword;
    c.quiet = true; // autocompletion never opens a prompt: the SSH steps fail instead
    fetchMore(indexFor(root));
    return Access::Opening;
}

void SchemaTreeModel::reveal(const QString &connectionId, const QStringList &parts)
{
    const Node *root = rootById(QUuid::fromString(connectionId));
    if (root == nullptr || !root->conn->connected || parts.isEmpty()) {
        emit announcement(tr("Connect to find %1 in the tree").arg(parts.value(parts.size() - 1)),
                          true);
        return;
    }
    if (m_filter.active) { // the node may be hidden by the search
        clearFilter();
        emit filterCleared();
    }
    m_reveal = Reveal { root->conn->id, parts };
    advanceReveal();
}

namespace {
bool isRelation(ObjectKind kind)
{
    return kind == ObjectKind::Table || kind == ObjectKind::View
        || kind == ObjectKind::MaterializedView;
}
} // namespace

// The relation, or null; `toLoad` gets the first branch on the way whose children are not known.
SchemaTreeModel::Node *SchemaTreeModel::findForReveal(Node *n, const QStringList &target,
                                                      Node *&toLoad) const
{
    if ((n->state == Idle && n->hasChildren) || n->state == Loading) {
        toLoad = toLoad != nullptr ? toLoad : n;
        return nullptr;
    }
    for (const auto &child : n->children) {
        if (child->type != Node::Type::Object)
            continue;
        if (isRelation(child->kind) && child->path.parts == target)
            return child.get();
        // Databases and schemas are on the way only when they start the path; the folders of
        // databases, tables and views hold what is looked for, so they are all tried. The other
        // folders never do: they are not opened for this.
        const bool container
            = (child->kind == ObjectKind::Folder
               && (child->flavor == Flavor::Databases || child->flavor == Flavor::Tables
                   || child->flavor == Flavor::Views))
            || ((child->kind == ObjectKind::Database || child->kind == ObjectKind::Schema)
                && target.mid(0, child->path.parts.size()) == child->path.parts);
        if (container)
            if (Node *found = findForReveal(child.get(), target, toLoad))
                return found;
    }
    return nullptr;
}

void SchemaTreeModel::advanceReveal()
{
    if (!m_reveal)
        return;
    const Reveal reveal = *m_reveal;
    Node *root = rootById(reveal.id);
    if (root == nullptr || !attached(root)) {
        m_reveal.reset();
        return;
    }
    Node *toLoad = nullptr;
    if (Node *found = findForReveal(root, reveal.parts, toLoad)) {
        QVariantList ancestors;
        for (Node *p = found->parent; p != nullptr; p = p->parent)
            ancestors.prepend(QVariant::fromValue(indexFor(p)));
        m_reveal.reset();
        emit revealed(indexFor(found), ancestors);
        return;
    }
    if (toLoad == nullptr) {
        const QString name = reveal.parts.value(reveal.parts.size() - 1);
        m_reveal.reset();
        emit announcement(tr("%1 was not found in the tree").arg(name), true);
        return;
    }
    if (toLoad->state == Idle)
        defer(toLoad); // its answer calls advanceReveal() again
}

// ---- the database chooser ----------------------------------------------------------------------

bool SchemaTreeModel::canSwitchDatabase(const QString &connectionId) const
{
    const auto profile = m_list->profile(QUuid::fromString(connectionId));
    if (!profile)
        return false;
    const IDatabaseProvider *provider = m_registry->loadedProvider(profile->providerId);
    return provider != nullptr && provider->info().caps.testFlag(Capability::SwitchDatabase);
}

void SchemaTreeModel::requestDatabases(const QString &connectionId)
{
    if (!canSwitchDatabase(connectionId))
        return;
    const QUuid id = QUuid::fromString(connectionId);
    m_wantDatabases.insert(id);
    const Access access = ensureSession(connectionId);
    if (access == Access::Connected)
        sendDatabaseRequest(rootById(id));
    else if (access != Access::Opening)
        m_wantDatabases.remove(id);
}

void SchemaTreeModel::sendDatabaseRequest(Node *root)
{
    ConnData &c = *root->conn;
    if (!m_wantDatabases.remove(c.id) || c.session == nullptr)
        return;
    const auto profile = m_list->profile(c.id);
    const IDatabaseProvider *provider
        = profile ? m_registry->loadedProvider(profile->providerId) : nullptr;
    if (provider == nullptr)
        return;
    // An engine whose tree shows every database lists them at the root; the others on demand.
    const ObjectPath path = provider->info().caps.testFlag(Capability::MultipleDatabases)
        ? root->path
        : ObjectPath { { QStringLiteral("Databases") }, ObjectKind::Folder };
    m_databaseRequests.insert({ c.token, c.session->children(path) }, c.id);
}

// ---- passwords ---------------------------------------------------------------------------------

void SchemaTreeModel::onPasswordRead(QUuid id, const QString &password)
{
    Node *root = rootById(id);
    if (root == nullptr || root->conn->stage != ConnData::Stage::ReadingPassword)
        return;
    proceedConnect(root, password);
}

bool SchemaTreeModel::onPasswordFailed(QUuid id, const Error &error)
{
    Node *root = rootById(id);
    if (root == nullptr || root->conn->stage != ConnData::Stage::ReadingPassword)
        return false;
    root->conn->stage = ConnData::Stage::None;
    failNode(root, error);
    return true;
}

void SchemaTreeModel::providePassword(const QString &connectionId, const QString &password)
{
    Node *root = rootById(QUuid::fromString(connectionId));
    if (root == nullptr || root->conn->stage != ConnData::Stage::AwaitingPassword)
        return;
    if (m_credentials.remember)
        m_credentials.remember(root->conn->id, password);
    proceedConnect(root, password);
}

void SchemaTreeModel::cancelPassword(const QString &connectionId)
{
    Node *root = rootById(QUuid::fromString(connectionId));
    if (root == nullptr || root->conn->stage != ConnData::Stage::AwaitingPassword)
        return;
    root->conn->stage = ConnData::Stage::None;
    emit collapseRequested(indexFor(root));
    setChildren(root, {});
    setState(root, Idle);
}

} // namespace quarry::ui
