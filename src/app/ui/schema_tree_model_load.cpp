// Loading of the schema tree: the connection of a root, its session, the children of each node and
// the failures. Split from schema_tree_model.cpp.
#include "schema_tree_model.h"
#include "schema_tree_model_nodes.h"

#include <QDebug>
#include <QElapsedTimer>
#include <QSet>
#include <QTimer>

#include <algorithm>
#include <utility>

namespace quarry::ui {

// ---- loading -----------------------------------------------------------------------------------

namespace {
template<typename T> std::vector<std::unique_ptr<T>> one(std::unique_ptr<T> n)
{
    std::vector<std::unique_ptr<T>> v;
    v.push_back(std::move(n));
    return v;
}
} // namespace

void SchemaTreeModel::setChildren(Node *n, std::vector<std::unique_ptr<Node>> kids)
{
    const bool live = attached(rootOf(n));
    if (live && m_filter.active) {
        // The rows on show are those of the search: take them out, then let it place the new
        // ones ("Loading…", errors and "(empty)" never pass it).
        const bool visible = indexFor(n).isValid() && !n->shown.empty();
        if (visible)
            beginRemoveRows(indexFor(n), 0, static_cast<int>(n->shown.size()) - 1);
        n->shown.clear();
        n->children.clear();
        if (visible)
            endRemoveRows();
        for (auto &k : kids) {
            k->parent = n;
            k->hidden = true;
        }
        n->children = std::move(kids);
        applyFilter();
        emit filterChanged();
        return;
    }
    if (!n->children.empty()) {
        if (live)
            beginRemoveRows(indexFor(n), 0, static_cast<int>(n->children.size()) - 1);
        n->children.clear();
        if (live)
            endRemoveRows();
    }
    if (kids.empty())
        return;
    for (size_t i = 0; i < kids.size(); ++i) {
        kids[i]->parent = n;
        kids[i]->row = static_cast<int>(i);
    }
    if (live)
        beginInsertRows(indexFor(n), 0, static_cast<int>(kids.size()) - 1);
    n->children = std::move(kids);
    if (live)
        endInsertRows();
}

void SchemaTreeModel::setState(Node *n, LoadState state)
{
    if (n->state == state)
        return;
    n->state = state;
    if (attached(rootOf(n)))
        if (const QModelIndex i = indexFor(n); i.isValid())
            emit dataChanged(i, i, { LoadStateRole });
}

void SchemaTreeModel::setConnected(Node *root, bool connected)
{
    if (root->conn->connected == connected)
        return;
    root->conn->connected = connected;
    if (attached(root))
        if (const QModelIndex i = indexFor(root); i.isValid())
            emit dataChanged(i, i, { ConnectedRole });
    emit connectedChanged();
}

void SchemaTreeModel::load(Node *n)
{
    if (n->type == Node::Type::Connection) {
        connectRoot(n);
        return;
    }
    ConnData &c = *rootOf(n)->conn;
    if (c.session == nullptr) {
        failNode(n, Error { ErrorKind::Connection, tr("The connection is closed."), {}, {}, {} });
        return;
    }
    setState(n, Loading);
    auto row = std::make_unique<Node>();
    row->type = Node::Type::Loading;
    row->name = tr("Loading…");
    setChildren(n, one(std::move(row)));
    m_requests.insert({ c.token, c.session->children(n->path) }, n);
    if (!n->silent)
        emit announcement(tr("Loading…"), false);
}

void SchemaTreeModel::connectRoot(Node *root)
{
    ConnData &c = *root->conn;
    const auto profile = m_list->profile(c.id);
    if (!profile) {
        failNode(
            root,
            Error { ErrorKind::NotFound, tr("This connection no longer exists."), {}, {}, {} });
        return;
    }
    if (c.resume.empty()) { // a recovery keeps the tree on show
        setState(root, Loading);
        auto row = std::make_unique<Node>();
        row->type = Node::Type::Loading;
        row->name = tr("Loading…");
        setChildren(root, one(std::move(row)));
        emit announcement(tr("Loading…"), false);
    }
    c.interactive = !std::exchange(c.quiet, false);

    switch (profile->passwordMode) {
    case PasswordMode::None:
        proceedConnect(root, {});
        break;
    case PasswordMode::Saved:
        if (!m_credentials.read) {
            failNode(root,
                     Error { ErrorKind::Unsupported,
                             tr("The system keychain is not available."),
                             {},
                             {},
                             {} });
            break;
        }
        c.stage = ConnData::Stage::ReadingPassword;
        m_credentials.read(c.id);
        break;
    case PasswordMode::AskEveryTime:
        if (const auto pw = m_credentials.session ? m_credentials.session(c.id) : std::nullopt) {
            proceedConnect(root, *pw);
        } else {
            c.stage = ConnData::Stage::AwaitingPassword;
            emit passwordRequested(toId(c.id), profile->name, c.authFailed);
        }
        break;
    }
}

void SchemaTreeModel::setPreflight(ConnectionPreflight *preflight)
{
    m_preflight = preflight;
    if (preflight == nullptr)
        return;
    connect(preflight, &ConnectionPreflight::ready, this, &SchemaTreeModel::onPreflightReady);
    connect(preflight, &ConnectionPreflight::failed, this, &SchemaTreeModel::onPreflightFailed);
    connect(preflight, &ConnectionPreflight::cancelled, this,
            &SchemaTreeModel::onPreflightCancelled);
}

SchemaTreeModel::Node *SchemaTreeModel::rootByPreflight(int request) const
{
    const auto it = std::ranges::find_if(
        m_roots, [&](const auto &r) { return r->conn->preflight == request; });
    return it == m_roots.end() || request == 0 ? nullptr : it->get();
}

void SchemaTreeModel::proceedConnect(Node *root, const QString &password)
{
    ConnData &c = *root->conn;
    c.stage = ConnData::Stage::Opening;
    const auto profile = m_list->profile(c.id);
    if (!profile) {
        c.stage = ConnData::Stage::None;
        failNode(
            root,
            Error { ErrorKind::NotFound, tr("This connection no longer exists."), {}, {}, {} });
        return;
    }
    if (m_preflight != nullptr && ConnectionPreflight::usesSsh(*profile)) {
        c.stage = ConnData::Stage::Preflight;
        c.preflight = m_preflight->begin(*profile, password, c.interactive);
        return;
    }
    connectWith(root, *profile, Secrets { password });
}

void SchemaTreeModel::onPreflightReady(int request, const Secrets &secrets)
{
    Node *root = rootByPreflight(request);
    if (root == nullptr)
        return;
    ConnData &c = *root->conn;
    c.preflight = 0;
    c.stage = ConnData::Stage::Opening;
    const auto profile = m_list->profile(c.id);
    if (!profile) {
        c.stage = ConnData::Stage::None;
        failNode(
            root,
            Error { ErrorKind::NotFound, tr("This connection no longer exists."), {}, {}, {} });
        return;
    }
    connectWith(root, *profile, secrets);
}

void SchemaTreeModel::onPreflightFailed(int request, const Error &error)
{
    Node *root = rootByPreflight(request);
    if (root == nullptr)
        return;
    root->conn->preflight = 0;
    root->conn->stage = ConnData::Stage::None;
    failNode(root, error);
}

// The user dismissed the SSH secret or the host key prompt: the branch stays closed, as with the
// password prompt.
void SchemaTreeModel::onPreflightCancelled(int request)
{
    Node *root = rootByPreflight(request);
    if (root == nullptr)
        return;
    root->conn->preflight = 0;
    root->conn->stage = ConnData::Stage::None;
    emit collapseRequested(indexFor(root));
    setChildren(root, {});
    setState(root, Idle);
}

void SchemaTreeModel::connectWith(Node *root, const ConnectionProfile &profile,
                                  const Secrets &secrets)
{
    ConnData &c = *root->conn;
    // The plugin loads on a pool thread (once per engine). If the branch was closed, failed or
    // started again meanwhile, the serial no longer matches and the late answer is dropped.
    const quint64 serial = ++m_nextToken;
    c.loadSerial = serial;
    m_core->openSession(api::OpenConnection { profile.id, profile.providerId, profile.values },
                        secrets, this,
                        [this, id = c.id, serial](const Result<api::SessionId> &created) {
                            Node *node = rootById(id);
                            if (node == nullptr || node->conn->loadSerial != serial
                                || node->conn->stage != ConnData::Stage::Opening)
                                return false;
                            node->conn->loadSerial = 0;
                            if (!created) {
                                node->conn->stage = ConnData::Stage::None;
                                failNode(node, created.error());
                                return false;
                            }
                            openSession(node, created.value());
                            return true;
                        });
}

void SchemaTreeModel::openSession(Node *root, quarry::api::SessionId id)
{
    ConnData &c = *root->conn;
    c.token = ++m_nextToken;
    c.flatParts.clear();
    c.session = m_core->session(id); // owned by the core service, which has started opening it
    const quint64 t = c.token;
    Session *s = c.session;
    connect(s, &Session::opened, this, [this, t] { onSessionOpened(t); });
    connect(s, &Session::failed, this, [this, t](const Error &e) { onSessionFailed(t, e); });
    connect(s, &Session::childrenReady, this,
            [this, t](quint64 id, const ObjectPath &, std::vector<SchemaNode> nodes) {
                onChildrenReady(t, id, std::move(nodes));
            });
    connect(
        s, &Session::childrenFailed, this,
        [this, t](quint64 id, const ObjectPath &, const Error &e) { onChildrenFailed(t, id, e); });
    const std::vector<Node *> resume = std::exchange(c.resume, {});
    if (resume.empty())
        m_requests.insert({ t, s->children(root->path) }, root);
    for (Node *n : resume)
        m_requests.insert({ t, s->children(n->path) }, n);
}

void SchemaTreeModel::onSessionOpened(quint64 token)
{
    Node *root = rootByToken(token);
    if (root == nullptr)
        return;
    setConnected(root, true);
    root->conn->authFailed = false;
    if (m_preflight != nullptr)
        m_preflight->openSucceeded(root->conn->id);
    m_list->store()->touch(root->conn->id);
    sendDatabaseRequest(root);
}

void SchemaTreeModel::onSessionFailed(quint64 token, const Error &error)
{
    Node *root = rootByToken(token);
    if (root == nullptr || root->conn->stage != ConnData::Stage::Opening || root->conn->connected)
        return;
    // Open failed: the request queued behind it will fail with a generic message; the real one is
    // here.
    ConnData &c = *root->conn;
    Error shown = error;
    bool sshAuth = false;
    if (const auto profile = m_list->profile(c.id); profile && m_preflight != nullptr) {
        sshAuth = ConnectionPreflight::isSshAuthError(*profile, error);
        shown = m_preflight->openFailed(*profile, error);
    }
    if (error.kind == ErrorKind::Authentication && !sshAuth) {
        c.authFailed = true;
        if (m_credentials.forget) // a wrong password must not be tried again silently
            m_credentials.forget(c.id);
    }
    disposeSession(c);
    c.stage = ConnData::Stage::None;
    failNode(root, shown);
}

void SchemaTreeModel::onChildrenReady(quint64 token, quint64 requestId,
                                      std::vector<SchemaNode> nodes)
{
    if (const QUuid asked = m_databaseRequests.take({ token, requestId }); !asked.isNull()) {
        QStringList databases;
        for (const SchemaNode &sn : nodes)
            if (sn.path.kind == ObjectKind::Database)
                databases.append(sn.name);
        emit databasesListed(toId(asked), databases);
        return;
    }
    Node *n = m_requests.take({ token, requestId });
    if (n == nullptr)
        return;
    rootOf(n)->conn->recovering = false; // stale: the session was closed or the connection removed
    Node *root = rootOf(n);
    ConnData &conn = *root->conn;
    if (n == root && conn.flatParts.isEmpty()) {
        conn.stage = ConnData::Stage::None;
        setConnected(root, true); // the answer proves the session is open
        // shortcut: SQLite's single database "main" is not shown. The connection row already
        // names the file, so its children (Tables, Views, Indexes) are listed directly under it;
        // the paths keep "main", only the level is left out. Another engine, or SQLite with
        // attached databases, lists its databases as always. Revisit if another engine has one
        // default.
        if (nodes.size() == 1 && nodes.front().path.kind == ObjectKind::Database
            && nodes.front().path.parts == QStringList { QStringLiteral("main") }) {
            conn.flatParts = nodes.front().path.parts;
            m_requests.insert({ conn.token, conn.session->children(nodes.front().path) }, root);
            return; // the "Loading…" row stays until the second answer
        }
    }
    const size_t count = nodes.size();
    std::vector<std::unique_ptr<Node>> kids;
    // The relations of a database without schemas or of a schema, and the second answer of the
    // flattened SQLite root, are regrouped into Tables, Views, Indexes...
    const bool relations = n != root && n->type == Node::Type::Object
        && (n->kind == ObjectKind::Database || n->kind == ObjectKind::Schema);
    if (n == root && !conn.flatParts.isEmpty())
        kids = relationFolders(root, conn.flatParts, std::move(nodes));
    else if (n == root)
        kids = connectionFolders(root, std::move(nodes));
    else if (relations)
        kids = relationFolders(root, n->path.parts, std::move(nodes));
    else {
        kids.reserve(std::max<size_t>(nodes.size(), 1));
        // A folder's own parent (Database, Schema or the connection) names what it holds.
        const bool listing = n->kind == ObjectKind::Folder && n->type == Node::Type::Object
            && n->flavor != Flavor::Plain;
        for (auto &sn : nodes)
            kids.push_back(makeObject(std::move(sn)));
        if (kids.empty()) {
            auto empty = std::make_unique<Node>();
            empty->type = Node::Type::Empty;
            empty->name = tr("(empty)");
            kids.push_back(std::move(empty));
        }
        if (listing)
            n->detail = QString::number(count);
    }
    setChildren(n, std::move(kids));
    setState(n, Loaded);
    if (n->type == Node::Type::Object && n->flavor != Flavor::Plain && !n->detail.isEmpty())
        if (const QModelIndex i = indexFor(n); i.isValid())
            emit dataChanged(i, i, { DetailRole });
    if (m_filter.active) { // the count of what is left to look into
        applyFilter();
        emit filterChanged();
    }
    if (n == root)
        emit announcement(tr("Connected to %1").arg(rootData(root, NameRole).toString()), false);
    if (m_reveal && conn.id == m_reveal->id)
        advanceReveal();
}

std::unique_ptr<SchemaTreeModel::Node> SchemaTreeModel::makeObject(SchemaNode &&sn)
{
    auto k = std::make_unique<Node>();
    k->kind = sn.path.kind;
    k->hasChildren = sn.hasChildren;
    k->name = std::move(sn.name);
    k->detail = std::move(sn.detail);
    k->path = std::move(sn.path);
    return k;
}

std::unique_ptr<SchemaTreeModel::Node>
SchemaTreeModel::makeFolder(Flavor flavor, const QString &name, QStringList parts) const
{
    auto f = std::make_unique<Node>();
    f->kind = ObjectKind::Folder;
    f->flavor = flavor;
    f->hasChildren = true;
    f->name = name;
    f->path = ObjectPath { std::move(parts), ObjectKind::Folder };
    return f;
}

// A folder the app fills itself: loaded already, with the count as its secondary text.
void SchemaTreeModel::fillFolder(Node *folder, std::vector<std::unique_ptr<Node>> kids)
{
    folder->detail = QString::number(kids.size());
    if (kids.empty()) {
        auto empty = std::make_unique<Node>();
        empty->type = Node::Type::Empty;
        empty->name = tr("(empty)");
        kids.push_back(std::move(empty));
    }
    for (size_t i = 0; i < kids.size(); ++i) {
        kids[i]->parent = folder;
        kids[i]->row = static_cast<int>(i);
    }
    folder->children = std::move(kids);
    folder->state = Loaded;
}

Capabilities SchemaTreeModel::capabilitiesOf(const Node *root) const
{
    const auto profile = m_list->profile(root->conn->id);
    if (!profile)
        return {};
    // The plugin is loaded already: the connection was created from it.
    const IDatabaseProvider *provider = m_registry->loadedProvider(profile->providerId);
    return provider != nullptr ? provider->info().caps : Capabilities();
}

// A connection's own children: Databases (what the provider listed) and Users.
std::vector<std::unique_ptr<SchemaTreeModel::Node>>
SchemaTreeModel::connectionFolders(Node *root, std::vector<SchemaNode> &&nodes)
{
    std::vector<std::unique_ptr<Node>> out;
    auto databases
        = makeFolder(Flavor::Databases, tr("Databases"), { QStringLiteral("Databases") });
    std::vector<std::unique_ptr<Node>> kids;
    kids.reserve(nodes.size());
    for (auto &sn : nodes)
        kids.push_back(makeObject(std::move(sn)));
    fillFolder(databases.get(), std::move(kids));
    out.push_back(std::move(databases));
    // Loaded when expanded, like any provider folder.
    if (capabilitiesOf(root).testFlag(Capability::Users))
        out.push_back(makeFolder(Flavor::Users, tr("Users"), { QStringLiteral("Users") }));
    return out;
}

// What a database (no schemas) or a schema holds. `baseParts` is its path: the Indexes request is
// {baseParts + "Indexes", Folder}. A provider that already returns folders called Tables, Views or
// Indexes (SQLite) keeps them; relations that arrive mixed are grouped here in memory.
std::vector<std::unique_ptr<SchemaTreeModel::Node>>
SchemaTreeModel::relationFolders(Node *root, const QStringList &baseParts,
                                 std::vector<SchemaNode> &&nodes)
{
    const bool hasSchemas = std::ranges::any_of(
        nodes, [](const SchemaNode &sn) { return sn.path.kind == ObjectKind::Schema; });
    std::vector<std::unique_ptr<Node>> out;
    if (hasSchemas) { // a database of schemas: each schema has its own Tables, Views, Indexes
        out.reserve(nodes.size());
        for (auto &sn : nodes)
            out.push_back(makeObject(std::move(sn)));
        if (out.empty()) {
            auto empty = std::make_unique<Node>();
            empty->type = Node::Type::Empty;
            empty->name = tr("(empty)");
            out.push_back(std::move(empty));
        }
        return out;
    }

    std::vector<std::unique_ptr<Node>> tables;
    std::vector<std::unique_ptr<Node>> views;
    std::vector<std::unique_ptr<Node>> other;
    std::unique_ptr<Node> tablesFolder;
    std::unique_ptr<Node> viewsFolder;
    std::unique_ptr<Node> indexesFolder;
    std::vector<std::unique_ptr<Node>> otherFolders;
    for (auto &sn : nodes) {
        switch (sn.path.kind) {
        case ObjectKind::Table:
            tables.push_back(makeObject(std::move(sn)));
            break;
        case ObjectKind::View:
        case ObjectKind::MaterializedView:
            views.push_back(makeObject(std::move(sn)));
            break;
        case ObjectKind::Folder: {
            const QString key = sn.path.parts.value(sn.path.parts.size() - 1);
            auto f = makeObject(std::move(sn));
            if (key == QLatin1String("Tables") && !tablesFolder) {
                f->flavor = Flavor::Tables;
                tablesFolder = std::move(f);
            } else if (key == QLatin1String("Views") && !viewsFolder) {
                f->flavor = Flavor::Views;
                viewsFolder = std::move(f);
            } else if (key == QLatin1String("Indexes") && !indexesFolder) {
                f->flavor = Flavor::Indexes;
                indexesFolder = std::move(f);
            } else {
                otherFolders.push_back(std::move(f));
            }
            break;
        }
        default:
            other.push_back(makeObject(std::move(sn)));
            break;
        }
    }
    if (!tablesFolder) {
        tablesFolder = makeFolder(Flavor::Tables, tr("Tables"),
                                  baseParts + QStringList { QStringLiteral("Tables") });
        fillFolder(tablesFolder.get(), std::move(tables));
    }
    if (!viewsFolder) {
        viewsFolder = makeFolder(Flavor::Views, tr("Views"),
                                 baseParts + QStringList { QStringLiteral("Views") });
        fillFolder(viewsFolder.get(), std::move(views));
    }
    if (!indexesFolder) // real, so the provider lists them when it is expanded
        indexesFolder = makeFolder(Flavor::Indexes, tr("Indexes"),
                                   baseParts + QStringList { QStringLiteral("Indexes") });
    if (const auto profile = m_list->profile(root->conn->id); profile && profile->acceptsDataFiles)
        tablesFolder->name = tr("Sheets");
    const QStringList tablesParts = tablesFolder->path.parts;
    out.push_back(std::move(tablesFolder));
    // The project's migrations: a sibling of Tables, right behind it.
    if (QString key; const MigrationFeed *feed = feedFor(root, tablesParts.value(0), &key))
        out.push_back(makeMigrationsNode(baseParts, *feed, key));
    out.push_back(std::move(viewsFolder));
    out.push_back(std::move(indexesFolder));
    // Like Indexes: the provider lists them when the folder is expanded.
    const Capabilities caps = capabilitiesOf(root);
    const auto addFolder
        = [&](Capability needed, Flavor flavor, const QString &name, const QString &key) {
              if (caps.testFlag(needed))
                  out.push_back(makeFolder(flavor, name, baseParts + QStringList { key }));
          };
    addFolder(Capability::Sequences, Flavor::Sequences, tr("Sequences"),
              QStringLiteral("Sequences"));
    addFolder(Capability::Routines, Flavor::Functions, tr("Functions"),
              QStringLiteral("Functions"));
    addFolder(Capability::Routines, Flavor::Procedures, tr("Procedures"),
              QStringLiteral("Procedures"));
    addFolder(Capability::Triggers, Flavor::Triggers, tr("Triggers"), QStringLiteral("Triggers"));
    if (!other.empty()) {
        auto folder = makeFolder(Flavor::Other, tr("Other"),
                                 baseParts + QStringList { QStringLiteral("Other") });
        fillFolder(folder.get(), std::move(other));
        out.push_back(std::move(folder));
    }
    for (auto &f : otherFolders)
        out.push_back(std::move(f));
    return out;
}

void SchemaTreeModel::onChildrenFailed(quint64 token, quint64 requestId, const Error &error)
{
    Node *n = m_requests.take({ token, requestId });
    if (n == nullptr)
        return;
    const ConnData &c = *rootOf(n)->conn;
    if (error.kind == ErrorKind::Connection && c.connected && !c.recovering) {
        recover(n);
        return;
    }
    failNode(n, error);
}

void SchemaTreeModel::recover(Node *n)
{
    Node *root = rootOf(n);
    ConnData &c = *root->conn;
    std::vector<Node *> pending { n };
    for (auto it = m_requests.cbegin(); it != m_requests.cend(); ++it)
        if (it.key().first == c.token)
            pending.push_back(it.value());
    disposeSession(c);
    c.stage = ConnData::Stage::None;
    setConnected(root, false);
    c.resume = std::move(pending);
    c.recovering = true;
    emit announcement(tr("Connection lost. Reconnecting…"), false);
    connectRoot(root);
}

void SchemaTreeModel::failNode(Node *n, const Error &error)
{
    auto row = std::make_unique<Node>();
    row->type = Node::Type::Error;
    row->name = error.message.isEmpty() ? tr("Something went wrong.") : error.message;
    row->detail = error.detail;
    const QString message = row->name;
    Node *root = rootOf(n);
    if (m_reveal && root->conn->id == m_reveal->id)
        m_reveal.reset();
    if (n == root) {
        root->conn->stage = ConnData::Stage::None;
        if (root->conn->session != nullptr && error.kind != ErrorKind::Cancelled) {
            disposeSession(*root->conn);
            setConnected(root, false);
        }
    }
    setChildren(n, one(std::move(row)));
    setState(n, Failed);
    if (m_filter.active) {
        applyFilter();
        emit filterChanged();
    }
    emit announcement(message, true);
}

void SchemaTreeModel::retry(const QModelIndex &index)
{
    if (!index.isValid())
        return;
    Node *n = node(index);
    if (n->type == Node::Type::Error && n->parent != nullptr)
        n = n->parent;
    if (n->state != Failed)
        return;
    emit metadataInvalidated(toId(rootOf(n)->conn->id));
    defer(n);
}

// ---- the table editor --------------------------------------------------------------------------

bool SchemaTreeModel::canEditTables(const QString &connectionId) const
{
    const Node *root = rootById(QUuid::fromString(connectionId));
    const auto profile
        = root != nullptr && root->conn->connected ? m_list->profile(root->conn->id) : std::nullopt;
    const IDatabaseProvider *provider
        = profile ? m_registry->loadedProvider(profile->providerId) : nullptr;
    return provider != nullptr && provider->dialect().tableDdl().supported;
}

QVariantMap SchemaTreeModel::tableScopeOf(const QModelIndex &index) const
{
    QVariantMap out { { QStringLiteral("valid"), false } };
    if (!index.isValid() || index.model() != this || !canEditTables(connectionIdOf(index)))
        return out;
    const Node *root = rootOf(node(index));
    const ObjectKind kind = capabilitiesOf(root).testFlag(Capability::Schemas)
        ? ObjectKind::Schema
        : ObjectKind::Database;
    QStringList parts = root->conn->flatParts;
    for (const Node *n = node(index); n != root && parts.isEmpty(); n = n->parent)
        if (n->type == Node::Type::Object && n->kind == kind)
            parts = n->path.parts;
    if (parts.isEmpty())
        return out;
    out.insert(QStringLiteral("valid"), true);
    out.insert(QStringLiteral("connectionId"), connectionIdOf(index));
    out.insert(QStringLiteral("parts"), parts);
    return out;
}

void SchemaTreeModel::refreshTables(const QString &connectionId, const QStringList &scope,
                                    const QStringList &table)
{
    Node *root = rootById(QUuid::fromString(connectionId));
    if (root == nullptr || !root->conn->connected || scope.isEmpty())
        return;
    emit metadataInvalidated(connectionId);

    const auto loaded = [](const Node *n) { return n->state == Loaded || n->state == Failed; };
    std::vector<Node *> stale;
    const auto collect = [&](const auto &self, Node *n) -> void {
        const bool flat = n == root && root->conn->flatParts == scope;
        if (!flat && (n == root || n->path.parts != scope || n->kind == ObjectKind::Folder)) {
            for (const auto &child : n->children)
                if (child->type == Node::Type::Object)
                    self(self, child.get());
            return;
        }
        if (table.isEmpty() && !flat) { // the app fills Tables from the answer of the scope
            if (loaded(n))
                stale.push_back(n);
            return;
        }
        for (const auto &folder : n->children) {
            if (folder->flavor == Flavor::Indexes
                || (folder->flavor == Flavor::Tables && flat && table.isEmpty())) {
                if (loaded(folder.get()))
                    stale.push_back(folder.get());
            } else if (folder->flavor == Flavor::Tables) {
                for (const auto &child : folder->children)
                    if (child->path.parts == table && loaded(child.get()))
                        stale.push_back(child.get());
            }
        }
    };
    collect(collect, root);

    for (Node *n : stale) {
        // What hangs from it goes away: nothing in flight may still point there.
        const auto below = [n](const Node *d) {
            for (d = d->parent; d != nullptr; d = d->parent)
                if (d == n)
                    return true;
            return false;
        };
        m_requests.removeIf([&](const auto &request) { return below(request.value()); });
        std::erase_if(root->conn->deferred, below);
        n->silent = true;
        defer(n);
    }
}

} // namespace quarry::ui
