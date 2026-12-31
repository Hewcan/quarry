#pragma once

// The private node types of SchemaTreeModel, shared by its implementation files
// (schema_tree_model*.cpp). Not for use outside them.
#include "schema_tree_model.h"

#include <memory>
#include <vector>

namespace quarry::ui {

// A connection id as the text the tree and its keys use.
inline QString toId(const QUuid &id)
{
    return id.toString(QUuid::WithoutBraces);
}

struct SchemaTreeModel::ConnData
{
    enum class Stage { None, ReadingPassword, AwaitingPassword, Preflight, Opening };

    QUuid id;
    Stage stage = Stage::None;
    quint64 token = 0; // identifies the current Session in m_requests and in its lambdas
    Session *session = nullptr; // child of the model
    quint64 loadSerial = 0; // the plugin load in flight (stage Opening, no session yet); 0 = none
    bool connected = false;
    bool authFailed = false; // the last attempt was refused: the prompt says so
    int preflight = 0; // ConnectionPreflight request in flight, 0 = none
    bool quiet = false; // opened for autocompletion: never prompts (ensureSession)
    bool interactive = true; // the attempt in progress may prompt (quiet, consumed by connectRoot)
    std::vector<Node *>
        deferred; // nodes of this branch marked Loading whose request is not sent yet
    // SQLite's single database "main" is not shown: its parts, while the second answer (the
    // children of that database) is awaited and while it is loaded. Empty otherwise.
    QStringList flatParts;
    // The session was lost: the nodes to ask again once the new one is being opened.
    std::vector<Node *> resume;
    bool recovering = false; // one automatic reopening, until a request succeeds again
};

struct SchemaTreeModel::FilterCtx
{
    QString needle; // folded
    bool ascii = true;
    int scope = Everything;
    int count = 0;
    bool incomplete = false;
    std::vector<Node *> unloaded; // of open connections: to be loaded for this search
};

struct SchemaTreeModel::Node
{
    // Group: a folder of connections. It owns no children: its connections are in `shown`, always
    // (with or without a search), and stay owned by m_roots.
    enum class Type : uint8_t { Connection, Object, Loading, Error, Empty, Group };

    Type type = Type::Object;
    LoadState state = Idle;
    bool hasChildren = false;
    bool hidden = false; // by the search; only meaningful while it is active
    bool matched = false; // by the search itself, not only because a descendant did
    bool keep = false; // wanted by the search being computed
    bool silent = false; // loading for a search: not announced
    Flavor flavor = Flavor::Plain; // folders only
    ObjectKind kind = ObjectKind::Table;
    int row = 0; // among the visible siblings while a search is active
    // Connections: the row in ConnectionListModel. Groups: the place in its folder list.
    int sourceRow = 0;
    Node *parent = nullptr; // of a connection: the group it is in, if any
    QString name; // error rows: the message
    QString detail; // error rows: the technical text; folders: how many items
    MigrationState migState = MigrationState::Pending; // migration leaves
    qint64 batch = -1; // migration leaves: -1 = none
    QString scopeDb; // Migrations folders: the database key of the settings it shows
    ObjectPath path;
    std::vector<std::unique_ptr<Node>> children;
    std::vector<Node *> shown; // children that pass the search (only while it is active)
    std::vector<Node *> next; // scratch of the recompute
    std::unique_ptr<ConnData> conn; // connection nodes only
    QUuid folderId; // groups only
};

} // namespace quarry::ui
