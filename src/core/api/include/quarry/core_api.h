#pragma once

// The only surface the UI uses to talk to core (ARCHITECTURE.md section 2): commands go in,
// events come out. Both are plain values that round-trip through JSON, so the same contract can
// later cross a process or a thread boundary. Secrets are never part of a command: they travel
// beside OpenConnection (CoreService::openSession) and are never serialized.

#include <quarry/object_path.h>
#include <quarry/provider_api.h>
#include <quarry/result.h>

#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QUuid>
#include <QVariantList>
#include <QVariantMap>

#include <optional>
#include <variant>
#include <vector>

namespace quarry::api {

// Identifies one open connection of a CoreService. 0 is never a valid session.
using SessionId = quint64;

struct PlannedChange
{
    QString sql;
    QVariantList parameters;
    bool expectOneRow = true;
};

// --- commands ---------------------------------------------------------------------------------

struct OpenConnection // the answer is sessionOpened / sessionFailed
{
    QUuid connectionId;
    QString providerId;
    QVariantMap values; // no secrets
};
struct RunQuery // single statement; queryStarted ... queryFinished / queryFailed / queryCancelled
{
    SessionId session = 0;
    QString sql;
    QVariantList parameters;
    int fetchSize = 500;
};
struct FetchMore
{
    SessionId session = 0;
    qint64 maxRows = 0;
};
struct ListChildren // listTables is ListChildren of a schema/database path
{
    SessionId session = 0;
    quint64 requestId = 0; // chosen by the caller, echoed in the answer
    ObjectPath parent;
};
struct DescribeTable
{
    SessionId session = 0;
    quint64 requestId = 0;
    ObjectPath table;
};
struct ApplyChanges
{
    SessionId session = 0;
    std::vector<PlannedChange> statements;
};
struct CancelOperation
{
    SessionId session = 0;
};
struct CloseSession
{
    SessionId session = 0;
};

using Command = std::variant<OpenConnection, RunQuery, FetchMore, ListChildren, DescribeTable,
                             ApplyChanges, CancelOperation, CloseSession>;

// Shorthand for the commands the card names.
inline ListChildren listTables(SessionId session, quint64 requestId, ObjectPath schema)
{
    return ListChildren { session, requestId, std::move(schema) };
}

// --- events -----------------------------------------------------------------------------------

struct SessionOpened
{
    SessionId session = 0;
    ServerInfo info;
};
struct SessionFailed
{
    SessionId session = 0;
    Error error;
};
struct QueryStarted
{
    SessionId session = 0;
};
struct ColumnsReady
{
    SessionId session = 0;
    QStringList names;
};
// The rows themselves are not serialized: bulk data stays in-process as a shared ResultBatch
// (CoreService::batchReady). The event only reports how many arrived.
struct BatchReceived
{
    SessionId session = 0;
    qint64 rows = 0;
};
struct QueryFinished
{
    SessionId session = 0;
    qint64 elapsedMs = 0;
    qint64 rowsFetched = 0;
    std::optional<qint64> affectedRows;
    QStringList notices;
    bool atEnd = false;
};
struct QueryFailed
{
    SessionId session = 0;
    Error error;
};
struct QueryCancelled
{
    SessionId session = 0;
};
struct ChildrenListed // answer to ListChildren
{
    SessionId session = 0;
    quint64 requestId = 0;
    ObjectPath parent;
    std::vector<SchemaNode> nodes;
};
struct ChildrenFailed
{
    SessionId session = 0;
    quint64 requestId = 0;
    ObjectPath parent;
    Error error;
};
struct TableDescribed
{
    SessionId session = 0;
    quint64 requestId = 0;
    ObjectPath table;
    TableDetails details; // JSON carries the column names and the primary key only
};
struct DescribeFailed
{
    SessionId session = 0;
    quint64 requestId = 0;
    ObjectPath table;
    Error error;
};
struct ChangesApplied
{
    SessionId session = 0;
    int statements = 0;
};
struct ChangesFailed
{
    SessionId session = 0;
    int statementIndex = -1; // -1: begin/commit/busy
    Error error;
};
// The structure of the database may have changed (applied changes or a DDL statement ran): cached
// schema views of `session` are stale.
struct SchemaChanged
{
    SessionId session = 0;
};
struct SessionClosed
{
    SessionId session = 0;
};

using Event = std::variant<SessionOpened, SessionFailed, QueryStarted, ColumnsReady, BatchReceived,
                           QueryFinished, QueryFailed, QueryCancelled, ChildrenListed,
                           ChildrenFailed, TableDescribed, DescribeFailed, ChangesApplied,
                           ChangesFailed, SchemaChanged, SessionClosed>;

// --- serialization ----------------------------------------------------------------------------
// {"type": "<name>", ...fields}. Names are the lowerCamelCase of the struct, e.g. "runQuery".

QJsonObject toJson(const Command &command);
std::optional<Command> commandFromJson(const QJsonObject &object);
QJsonObject toJson(const Event &event);
std::optional<Event> eventFromJson(const QJsonObject &object);

// The session an event or command belongs to (0 for OpenConnection).
SessionId sessionOf(const Command &command);
SessionId sessionOf(const Event &event);

} // namespace quarry::api
