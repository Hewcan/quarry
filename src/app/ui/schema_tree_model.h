#pragma once

#include "connection_list_model.h"
#include "connection_preflight.h"

#include <quarry/core_service.h>
#include <quarry/migration_source.h>
#include <quarry/object_path.h>
#include <quarry/provider_api.h>
#include <quarry/provider_registry.h>
#include <quarry/result.h>
#include <quarry/session.h>

#include <QAbstractItemModel>
#include <QHash>
#include <QStringList>
#include <QUuid>
#include <QVariantList>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace quarry::ui {

// What the tree shows of the migrations of one database of a connection (H12 phase B). The
// MigrationController pushes it (setMigrations): the model never queries anything, so a database
// whose migrations were not read yet says so instead of reading them.
struct MigrationFeed
{
    // Unconfigured: no Migrations folder. NotRead: configured, no report yet (not connected, or
    // the first inspection has not started). Reading: an inspection is running and there is no
    // report yet. Ready: `report` is the last one. Failed: the last inspection failed (`message`).
    enum class State : uint8_t { Unconfigured, NotRead, Reading, Ready, Failed };

    State state = State::Unconfigured;
    quarry::MigrationReport report;
    QString message;
};

// What the tree needs from the keychain and the per-session password memory. The controller
// wires it to CredentialStore (or to the test backend) and forwards the results to
// onPasswordRead() / onPasswordFailed().
struct SchemaCredentials
{
    std::function<void(QUuid)> read;
    std::function<std::optional<QString>(QUuid)> session;
    std::function<void(QUuid, QString)> remember;
    std::function<void(QUuid)> forget;
};

// The sidebar tree. Top level = the folders of connections, then the saved connections in none
// (mirrors ConnectionListModel, which stays the single source of truth for name, color,
// production, folder...). A folder holds only connections and is always loaded. Expanding a
// connection opens its metadata Session and lists its children; every other node loads its
// children when expanded
// (canFetchMore/fetchMore -> Session::children). While a request is pending the node has one
// synthetic "Loading…" child; on failure one synthetic error child (name = message, detail =
// technical text); a node that answers with no children gets one synthetic "(empty)" child, so
// a screen reader never says "expanded" about a node with nothing under it. Nodes the provider
// reports without children (leaves) have no expander at all.
//
// Migrations (H12 phase B): right behind the Tables folder of a database whose migrations are
// configured (its sibling, at the same depth) is a virtual folder Migrations with Pending, Applied
// and (only if there are) Orphans, filled from the last MigrationReport the controller pushed. Each
// migration is a leaf; opening it is the UI's business (migrationOf). The settings are per
// (connection, database): the Tables folder of database D shows the feed of D, and the one of the
// connection's own database (SQLite, or the profile's fixed database) the feed with database "".
//
// Object tree v2 (H12 phase A): the app adds folders the providers do not return, grouping what
// they do. Under a connection: Databases (every database) and Users (only with Capability::Users;
// loaded when expanded), or, for SQLite's single database, Tables, Views and Indexes directly.
// Under a database without schemas, or a schema: Tables, Views, Indexes and, with the capabilities
// of the provider (H30), Sequences, Functions, Procedures and Triggers (all but Tables and Views
// loaded when expanded), and Other (only when something else came back). The ObjectPath of a table
// or view never changes.
//
// The search box (setFilter) hides, inside this model, every node that neither matches nor has a
// matching descendant; the connections stay unless connections are what is searched. It never
// opens a connection, but loads what an open one has not listed yet. Rows leave and join with
// insert/remove signals, never a reset.
class SchemaTreeModel : public QAbstractItemModel
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Owned by ConnectionController")

    // Ids of the connections whose session is open.
    Q_PROPERTY(QStringList connectedIds READ connectedIds NOTIFY connectedChanged FINAL)
    // The search in force.
    Q_PROPERTY(bool filterActive READ filterActive NOTIFY filterChanged FINAL)
    Q_PROPERTY(int filterCount READ filterCount NOTIFY filterChanged FINAL)
    // Some connection or folder was not loaded, so the results may be incomplete.
    Q_PROPERTY(bool filterIncomplete READ filterIncomplete NOTIFY filterChanged FINAL)

public:
    enum Role {
        NameRole = Qt::UserRole + 1,
        // "connectionFolder", "connection", "database", "table"... or "loading", "error", "empty"
        KindRole,
        DetailRole,
        ConnectionIdRole,
        ProviderNameRole,
        SummaryRole,
        ColorIndexRole,
        ColorNameRole,
        ProductionRole,
        ConnectedRole, // connection nodes: the session is open
        LoadStateRole, // LoadState
        PositionRole, // 1-based position among the siblings
        SetSizeRole, // number of siblings
        MigrationStateRole, // migration leaves: "pending" | "applied" | "orphan", else ""
        BatchRole, // migration leaves with a batch: the batch, else -1
        DisplayNameRole, // what the row shows: the name, or a migration's name without its date
        FilterMatchesRole, // under a search: how many results are below this node (else 0)
        ConnectionColorRole, // color index of the connection the node belongs to, -1 = none
        FolderIdRole, // folders of connections and the connections in one: its id, else ""
        FolderCollapsedRole, // folders of connections: how the user left it
    };
    Q_ENUM(Role)

    enum LoadState { Idle, Loading, Loaded, Failed };
    Q_ENUM(LoadState)

    // Why the search box filters (UX.md, "Tree search"). The numbers are stored in the layout
    // settings: only append.
    enum FilterScope { Everything, Connections, Databases, Tables, Views, Users, Migrations };
    Q_ENUM(FilterScope)

    // `registry` is only read (loaded providers' capabilities); connections are opened through
    // `core`.
    explicit SchemaTreeModel(ConnectionListModel *connections, quarry::ProviderRegistry *registry,
                             quarry::CoreService *core, QObject *parent = nullptr);
    // Closes every session.
    ~SchemaTreeModel() override;

    void setCredentials(SchemaCredentials credentials) { m_credentials = std::move(credentials); }
    // The SSH secret and host key step of connections that use a tunnel. Owned by the caller, who
    // keeps it alive as long as the model. Without one, such a connection is opened directly.
    void setPreflight(ConnectionPreflight *preflight);
    QStringList connectedIds() const;

    // Keychain results (forwarded by the controller). onPasswordFailed returns true when the
    // tree was waiting for that read.
    void onPasswordRead(QUuid id, const QString &password);
    bool onPasswordFailed(QUuid id, const quarry::Error &error);

    // The tree and the controller are cheap to ask: row of a connection node, or -1.
    Q_INVOKABLE QModelIndex indexOfConnection(const QString &connectionId) const;
    // The connection node of `index`'s branch (invalid for an invalid index or a folder of
    // connections; connectionIdOf() is "" then).
    Q_INVOKABLE QModelIndex connectionOf(const QModelIndex &index) const;
    // The row of a folder of connections, or invalid.
    Q_INVOKABLE QModelIndex indexOfFolder(const QString &folderId) const;
    Q_INVOKABLE QString connectionIdOf(const QModelIndex &index) const;
    Q_INVOKABLE bool isConnected(const QString &connectionId) const;
    // What "Open data" and "Show structure" need from a node: {openable, hasDdl, connectionId,
    // parts, kind, name}. Only tables, views and materialized views are openable; sequences,
    // functions, procedures and triggers have only their DDL (hasDdl).
    Q_INVOKABLE QVariantMap objectOf(const QModelIndex &index) const;
    // What "Open migration" needs from a migration leaf: {valid, connectionId, database, name,
    // state, batch}, with state "pending" | "applied" | "orphan" and batch -1 when there is none.
    // `database` is the settings key (empty for the connection's own database).
    Q_INVOKABLE QVariantMap migrationOf(const QModelIndex &index) const;
    // Where the migration settings of a node live: {valid, connectionId, database, base}. Valid for
    // a database node and for a SQLite or fixed-database connection node. `database` is the key
    // (empty for the connection's own database), `base` the name to show ("" = the connection).
    Q_INVOKABLE QVariantMap migrationScopeOf(const QModelIndex &index) const;
    // The database of a connection that the node sits in (a database node or anything under one),
    // "" when it is the connection's own database (H14: "Dump..." and "Restore..." of the menu).
    Q_INVOKABLE QString databaseOf(const QModelIndex &index) const;
    // The migrations of one database of a connection (key "" = its own database), as the
    // controller knows them (state Unconfigured removes the folder). Updates the folder in place,
    // keeping what is expanded.
    void setMigrations(const QString &connectionId, const QString &database,
                       const MigrationFeed &feed);
    // Error row or its parent: loads the parent's children again (and reconnects a connection).
    Q_INVOKABLE void retry(const QModelIndex &index);
    // Closes the session and opens a new one; the tree of the connection is loaded again.
    Q_INVOKABLE void reconnect(const QString &connectionId);
    // Closes the session and returns the connection's subtree to "not loaded".
    Q_INVOKABLE void disconnectConnection(const QString &connectionId);
    // Answer to passwordRequested(). An empty password is allowed.
    Q_INVOKABLE void providePassword(const QString &connectionId, const QString &password);
    // The user dismissed the password prompt.
    Q_INVOKABLE void cancelPassword(const QString &connectionId);

    // ---- the database chooser of the query tabs ----
    // The engine of the connection lets a tab pick the database (its plugin must be loaded).
    Q_INVOKABLE bool canSwitchDatabase(const QString &connectionId) const;
    // Ends with databasesListed(). Opens the connection like autocompletion does (never asks).
    Q_INVOKABLE void requestDatabases(const QString &connectionId);

    // ---- for autocompletion (CompletionController) ----
    enum class Access : uint8_t {
        Connected, // the metadata session is open
        Opening, // it is being opened (or the user is already expanding the connection)
        NeedsPassword, // opening it would prompt: nothing was done
        Unavailable, // no such connection, or the last attempt failed: the user retries in the tree
    };
    // The session of a connected connection (owned by the model), else nullptr.
    quarry::Session *metadataSession(const QString &connectionId) const;
    // Opens the session the way expanding the connection does, but never asks for a password.
    Access ensureSession(const QString &connectionId);
    // Finds the table or view `parts` in the tree, loading the branches on the way, and ends with
    // revealed(). Needs a connected connection (never opens one).
    // Also drops the search: the node may be hidden by it (filterCleared() tells the box).
    Q_INVOKABLE void reveal(const QString &connectionId, const QStringList &parts);

    // ---- the table editor (H31) ----
    // The connection is open and its engine lets the form create and alter tables.
    Q_INVOKABLE bool canEditTables(const QString &connectionId) const;
    // The database or schema a new table goes to when it is asked for from a node: {valid,
    // connectionId, parts}. Not valid above the schemas of an engine that has them.
    Q_INVOKABLE QVariantMap tableScopeOf(const QModelIndex &index) const;
    // The tables of `scope` changed: loads again the lists of tables and indexes that were loaded,
    // or only what hangs from `table` (its full path) when the list itself is the same.
    void refreshTables(const QString &connectionId, const QStringList &scope,
                       const QStringList &table);

    // ---- search ----
    // Filters by `text` (case and accent insensitive, empty = no filter), at once.
    Q_INVOKABLE void setFilter(const QString &text, int scope);
    Q_INVOKABLE void clearFilter();
    bool filterActive() const { return m_filter.active; }
    int filterCount() const { return m_filter.count; }
    bool filterIncomplete() const { return m_filter.incomplete; }
    // A node's identity across model resets, filter changes and moves between folders of
    // connections ("" for an invalid index).
    Q_INVOKABLE QString keyOf(const QModelIndex &index) const;
    // The nodes of `keys` that exist and are shown, top first. Only looks inside folders of
    // connections and nodes whose own key is in `keys`, so give it the expanded nodes plus the
    // one to select.
    Q_INVOKABLE QVariantList indexesOfKeys(const QStringList &keys) const;
    // The first node the search itself matched (not just an ancestor of one), or invalid.
    Q_INVOKABLE QModelIndex firstMatch() const;
    // The branches above `index`, top first.
    Q_INVOKABLE QVariantList ancestorsOf(const QModelIndex &index) const;

    QModelIndex index(int row, int column, const QModelIndex &parent = {}) const override;
    QModelIndex parent(const QModelIndex &child) const override;
    int rowCount(const QModelIndex &parent = {}) const override;
    int columnCount(const QModelIndex &parent = {}) const override;
    bool hasChildren(const QModelIndex &parent = {}) const override;
    bool canFetchMore(const QModelIndex &parent) const override;
    void fetchMore(const QModelIndex &parent) override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

signals:
    void connectedChanged();
    void databasesListed(const QString &connectionId, const QStringList &databases);
    // For the screen reader, without moving the focus.
    void announcement(const QString &text, bool assertive);
    // The node must be shown collapsed (disconnected, or the password prompt was dismissed).
    void collapseRequested(const QModelIndex &index);
    // reconnect(): the node was collapsed by it and must be shown open again.
    void expandRequested(const QModelIndex &index);
    // "Ask every time" and no password remembered for this run. `retry` = the last one failed.
    void passwordRequested(const QString &connectionId, const QString &name, bool retry);
    // The tree was loaded again (retry): the metadata cache of the connection is stale.
    void metadataInvalidated(const QString &connectionId);
    // reveal() found the node: `ancestors` (QModelIndex, top first) must be expanded to show it.
    void revealed(const QModelIndex &target, const QVariantList &ancestors);
    // The search was dropped by the model (reveal): the box must empty itself.
    void filterCleared();
    // The search changed or the tree changed under it: the view must expand the matches again.
    void filterChanged();

private:
    struct Node;
    struct ConnData;
    struct FilterCtx;
    // What a folder node is for. Plain = a folder of the provider (a table's Columns...).
    enum class Flavor : uint8_t {
        Plain,
        Databases,
        Users,
        Tables,
        Views,
        Indexes,
        Sequences,
        Functions,
        Procedures,
        Triggers,
        Other,
        Migrations, // a sibling of Tables, right behind it; from here on, only migrations
        MigrationsPending,
        MigrationsApplied,
        MigrationsOrphans,
        Migration, // a leaf
    };

    Node *node(const QModelIndex &index) const;
    QModelIndex indexFor(const Node *n) const;
    Node *rootOf(Node *n) const;
    bool attached(const Node *root) const;
    void renumberRoots();
    std::unique_ptr<Node> makeRoot(const QUuid &id) const;

    // ---- folders of connections ----
    std::unique_ptr<Node> makeGroup(const quarry::ConnectionFolder &folder) const;
    Node *groupById(const QUuid &folderId) const;
    // The group ConnectionListModel puts the connection in, null = the top level.
    Node *groupOf(const Node *root) const;
    // The rows of the top level (null) or of a group: folders first, then connections.
    std::vector<Node *> &topRows(Node *group);
    void takeRow(Node *n); // out of the rows it is in, with its signals
    void moveRow(Node *n, Node *group); // to its place there; the same group = after a rename
    void arrangeTop(); // fills m_nextRoots and the groups' `next` from `keep`
    void resetTop(); // the rows from scratch, inside a model reset
    void syncTop(); // brings the rows to what the list and the search say
    void onFoldersChanged();

    void fillRoots();
    void onSourceInserted(int first, int last);
    void onSourceRemoved(int first, int last);
    void onSourceChanged(int first, int last);
    void onSourceReset();
    void flushParked();

    void setChildren(Node *n, std::vector<std::unique_ptr<Node>> kids);
    // Tree v2: what the provider listed under `n`, regrouped into the folders of UX.md.
    std::vector<std::unique_ptr<Node>> connectionFolders(Node *root,
                                                         std::vector<quarry::SchemaNode> &&nodes);
    std::vector<std::unique_ptr<Node>> relationFolders(Node *root, const QStringList &baseParts,
                                                       std::vector<quarry::SchemaNode> &&nodes);
    std::unique_ptr<Node> makeFolder(Flavor flavor, const QString &name, QStringList parts) const;
    static void fillFolder(Node *folder, std::vector<std::unique_ptr<Node>> kids);
    quarry::Capabilities capabilitiesOf(const Node *root) const;

    // ---- migrations ----
    bool isOwnDatabase(const Node *root, const QString &database) const;
    const MigrationFeed *feedFor(const Node *root, const QString &database, QString *key) const;
    void syncMigrations(Node *root, Node *container, const QString &changedKey);
    std::unique_ptr<Node> makeMigrationsNode(const QStringList &baseParts,
                                             const MigrationFeed &feed, const QString &key) const;
    std::vector<std::unique_ptr<Node>> migrationChildren(const Node *folder,
                                                         const MigrationFeed &feed) const;
    std::vector<std::unique_ptr<Node>> groupChildren(Flavor group, const QStringList &groupParts,
                                                     const MigrationFeed &feed) const;
    void refreshMigrations(Node *folder, const MigrationFeed &feed);
    void syncGroup(Node *group, const MigrationFeed &feed);
    void mergeLeaves(Node *group, std::vector<std::unique_ptr<Node>> fresh);
    static std::unique_ptr<Node> makeNote(const QString &text);
    void insertAfter(Node *before, std::unique_ptr<Node> child);
    void removeChild(Node *child);

    // ---- search ----
    void computeFilter(FilterCtx &ctx);
    void applyFilter(); // recomputes and signals the rows that change
    void syncRows(Node *parent);
    static void commitRows(Node *n);
    static void showAll(Node *n);
    static void wantAll(Node *n);
    void commitFilter(const QString &text, int scope);
    bool filterWalk(Node *n, FilterCtx &ctx, bool forced);
    bool matches(const Node *n, const FilterCtx &ctx) const;
    static int matchesBelow(const Node *n);
    void restoreRows(Node *n);
    bool isShown(const Node *n) const;
    int visibleCount(const Node *parent) const;
    Node *visibleAt(const Node *parent, int row) const;
    void setState(Node *n, LoadState state);
    // fetchMore() only marks the node and queues the work: a view (or QAbstractItemModelTester)
    // may call it from inside a model-change handler, where changing the model again is illegal.
    void defer(Node *n);
    static std::unique_ptr<Node> makeObject(quarry::SchemaNode &&sn);
    void queueDrain();
    void drainDeferred();
    void load(Node *n);
    void connectRoot(Node *root);
    // The server closed the session under a request of `n`: opens a new one and asks again for
    // everything that was in flight, keeping the tree as it is.
    void recover(Node *n);
    void proceedConnect(Node *root, const QString &password);
    void connectWith(Node *root, const quarry::ConnectionProfile &profile,
                     const quarry::Secrets &secrets);
    void onPreflightReady(int request, const quarry::Secrets &secrets);
    void onPreflightFailed(int request, const quarry::Error &error);
    void onPreflightCancelled(int request);
    Node *rootByPreflight(int request) const;
    void openSession(Node *root, quarry::api::SessionId id);
    void failNode(Node *n, const quarry::Error &error);
    void disposeSession(ConnData &conn);
    void dropRequests(quint64 token);
    void setConnected(Node *root, bool connected);
    void onChildrenReady(quint64 token, quint64 requestId, std::vector<quarry::SchemaNode> nodes);
    void onChildrenFailed(quint64 token, quint64 requestId, const quarry::Error &error);
    void onSessionOpened(quint64 token);
    void onSessionFailed(quint64 token, const quarry::Error &error);
    void advanceReveal();
    void sendDatabaseRequest(Node *root);
    Node *findForReveal(Node *n, const QStringList &target, Node *&toLoad) const;
    Node *rootById(const QUuid &id) const;
    Node *rootByToken(quint64 token) const;
    QVariant rootData(const Node *root, int role) const;

    ConnectionListModel *m_list;
    quarry::ProviderRegistry *m_registry;
    quarry::CoreService *m_core;
    SchemaCredentials m_credentials;
    // Only compared and called, owned by the controller that owns this model too.
    ConnectionPreflight *m_preflight = nullptr;
    std::vector<std::unique_ptr<Node>> m_roots;
    // Roots whose row was removed: a rename moves the row (remove + insert), and the open
    // session must survive that. Whatever nobody claimed by the next event-loop turn is closed.
    std::vector<std::unique_ptr<Node>> m_parked;
    // (session token, request id) -> node with a request in flight. Entries of a closed session
    // are erased, so a late answer finds nothing and is ignored.
    QHash<std::pair<quint64, quint64>, Node *> m_requests;
    quint64 m_nextToken = 0;
    bool m_drainQueued = false;
    struct Reveal
    {
        QUuid id;
        QStringList parts;
    };
    std::optional<Reveal> m_reveal;
    QSet<QUuid> m_wantDatabases; // asked for while the connection was opening
    QHash<std::pair<quint64, quint64>, QUuid> m_databaseRequests; // (token, request id)

    struct Filter
    {
        bool active = false;
        bool incomplete = false;
        int count = 0;
        int scope = Everything;
        QString text; // as typed, trimmed
        QString folded; // case and accents removed
    };
    Filter m_filter;
    QHash<QUuid, QHash<QString, MigrationFeed>> m_feeds; // connection -> database key -> feed
    std::vector<std::unique_ptr<Node>> m_groups; // the folders of connections, by name
    std::vector<Node *> m_shownRoots; // the top level on show, in order (always up to date)
    std::vector<Node *> m_nextRoots; // the top level the running recompute wants
};

} // namespace quarry::ui
