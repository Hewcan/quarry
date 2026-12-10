#include <quarry/core_api.h>

#include <QJsonArray>
#include <QJsonValue>

#include <type_traits>

namespace quarry::api {

using namespace Qt::StringLiterals;

namespace {

QJsonValue num(quint64 v)
{
    return QJsonValue(static_cast<qint64>(v));
}

quint64 u64(const QJsonObject &o, const char *key)
{
    return static_cast<quint64>(o.value(QLatin1String(key)).toInteger());
}

qint64 i64(const QJsonObject &o, const char *key)
{
    return o.value(QLatin1String(key)).toInteger();
}

QString str(const QJsonObject &o, const char *key)
{
    return o.value(QLatin1String(key)).toString();
}

QJsonArray strings(const QStringList &list)
{
    QJsonArray a;
    for (const QString &s : list)
        a.append(s);
    return a;
}

QStringList stringsOf(const QJsonValue &v)
{
    QStringList out;
    for (const QJsonValue &s : v.toArray())
        out.append(s.toString());
    return out;
}

QJsonObject toJson(const ObjectPath &p)
{
    return { { "parts", strings(p.parts) }, { "kind", static_cast<int>(p.kind) } };
}

ObjectPath pathFrom(const QJsonValue &v)
{
    const QJsonObject o = v.toObject();
    return ObjectPath { stringsOf(o.value(QLatin1String("parts"))),
                        static_cast<ObjectKind>(o.value(QLatin1String("kind")).toInt()) };
}

QJsonObject toJson(const Error &e)
{
    QJsonObject o { { "kind", static_cast<int>(e.kind) },
                    { "message", e.message },
                    { "detail", e.detail },
                    { "sqlState", e.sqlState } };
    if (e.position)
        o.insert(QLatin1String("position"), *e.position);
    return o;
}

Error errorFrom(const QJsonValue &v)
{
    const QJsonObject o = v.toObject();
    Error e;
    e.kind = static_cast<ErrorKind>(o.value(QLatin1String("kind")).toInt());
    e.message = str(o, "message");
    e.detail = str(o, "detail");
    e.sqlState = str(o, "sqlState");
    if (o.contains(QLatin1String("position")))
        e.position = o.value(QLatin1String("position")).toInt();
    return e;
}

QJsonObject typed(const char *type, quint64 session)
{
    return { { "type", QLatin1String(type) }, { "session", num(session) } };
}

QJsonObject toJson(const OpenConnection &c)
{
    QJsonObject o = typed("openConnection", 0);
    o.remove(QLatin1String("session"));
    o.insert(QLatin1String("connectionId"), c.connectionId.toString(QUuid::WithoutBraces));
    o.insert(QLatin1String("providerId"), c.providerId);
    o.insert(QLatin1String("values"), QJsonObject::fromVariantMap(c.values));
    return o;
}

QJsonObject toJson(const RunQuery &c)
{
    QJsonObject o = typed("runQuery", c.session);
    o.insert(QLatin1String("sql"), c.sql);
    o.insert(QLatin1String("parameters"), QJsonArray::fromVariantList(c.parameters));
    o.insert(QLatin1String("fetchSize"), c.fetchSize);
    return o;
}

QJsonObject toJson(const FetchMore &c)
{
    QJsonObject o = typed("fetchMore", c.session);
    o.insert(QLatin1String("maxRows"), c.maxRows);
    return o;
}

QJsonObject toJson(const ListChildren &c)
{
    QJsonObject o = typed("listChildren", c.session);
    o.insert(QLatin1String("requestId"), num(c.requestId));
    o.insert(QLatin1String("parent"), toJson(c.parent));
    return o;
}

QJsonObject toJson(const DescribeTable &c)
{
    QJsonObject o = typed("describeTable", c.session);
    o.insert(QLatin1String("requestId"), num(c.requestId));
    o.insert(QLatin1String("table"), toJson(c.table));
    return o;
}

QJsonObject toJson(const ApplyChanges &c)
{
    QJsonObject o = typed("applyChanges", c.session);
    QJsonArray a;
    for (const PlannedChange &s : c.statements)
        a.append(QJsonObject { { "sql", s.sql },
                               { "parameters", QJsonArray::fromVariantList(s.parameters) },
                               { "expectOneRow", s.expectOneRow } });
    o.insert(QLatin1String("statements"), a);
    return o;
}

QJsonObject toJson(const CancelOperation &c)
{
    return typed("cancelOperation", c.session);
}

QJsonObject toJson(const CloseSession &c)
{
    return typed("closeSession", c.session);
}

// Events

QJsonObject toJson(const SessionOpened &e)
{
    QJsonObject o = typed("sessionOpened", e.session);
    o.insert(QLatin1String("product"), e.info.product);
    o.insert(QLatin1String("version"), e.info.version);
    return o;
}

QJsonObject toJson(const SessionFailed &e)
{
    QJsonObject o = typed("sessionFailed", e.session);
    o.insert(QLatin1String("error"), toJson(e.error));
    return o;
}

QJsonObject toJson(const QueryStarted &e)
{
    return typed("queryStarted", e.session);
}

QJsonObject toJson(const ColumnsReady &e)
{
    QJsonObject o = typed("columnsReady", e.session);
    o.insert(QLatin1String("names"), strings(e.names));
    return o;
}

QJsonObject toJson(const BatchReceived &e)
{
    QJsonObject o = typed("batchReceived", e.session);
    o.insert(QLatin1String("rows"), e.rows);
    return o;
}

QJsonObject toJson(const QueryFinished &e)
{
    QJsonObject o = typed("queryFinished", e.session);
    o.insert(QLatin1String("elapsedMs"), e.elapsedMs);
    o.insert(QLatin1String("rowsFetched"), e.rowsFetched);
    if (e.affectedRows)
        o.insert(QLatin1String("affectedRows"), *e.affectedRows);
    o.insert(QLatin1String("notices"), strings(e.notices));
    o.insert(QLatin1String("atEnd"), e.atEnd);
    return o;
}

QJsonObject toJson(const QueryFailed &e)
{
    QJsonObject o = typed("queryFailed", e.session);
    o.insert(QLatin1String("error"), toJson(e.error));
    return o;
}

QJsonObject toJson(const QueryCancelled &e)
{
    return typed("queryCancelled", e.session);
}

QJsonObject toJson(const ChildrenListed &e)
{
    QJsonObject o = typed("childrenListed", e.session);
    o.insert(QLatin1String("requestId"), num(e.requestId));
    o.insert(QLatin1String("parent"), toJson(e.parent));
    QJsonArray nodes;
    for (const SchemaNode &n : e.nodes)
        nodes.append(QJsonObject { { "path", toJson(n.path) },
                                   { "name", n.name },
                                   { "hasChildren", n.hasChildren },
                                   { "detail", n.detail } });
    o.insert(QLatin1String("nodes"), nodes);
    return o;
}

QJsonObject toJson(const ChildrenFailed &e)
{
    QJsonObject o = typed("childrenFailed", e.session);
    o.insert(QLatin1String("requestId"), num(e.requestId));
    o.insert(QLatin1String("parent"), toJson(e.parent));
    o.insert(QLatin1String("error"), toJson(e.error));
    return o;
}

QJsonObject toJson(const TableDescribed &e)
{
    QJsonObject o = typed("tableDescribed", e.session);
    o.insert(QLatin1String("requestId"), num(e.requestId));
    o.insert(QLatin1String("table"), toJson(e.table));
    QStringList columns;
    for (const ColumnDef &c : e.details.columns)
        columns.append(c.name);
    o.insert(QLatin1String("columns"), strings(columns));
    if (e.details.primaryKey)
        o.insert(QLatin1String("primaryKey"), strings(*e.details.primaryKey));
    return o;
}

QJsonObject toJson(const DescribeFailed &e)
{
    QJsonObject o = typed("describeFailed", e.session);
    o.insert(QLatin1String("requestId"), num(e.requestId));
    o.insert(QLatin1String("table"), toJson(e.table));
    o.insert(QLatin1String("error"), toJson(e.error));
    return o;
}

QJsonObject toJson(const ChangesApplied &e)
{
    QJsonObject o = typed("changesApplied", e.session);
    o.insert(QLatin1String("statements"), e.statements);
    return o;
}

QJsonObject toJson(const ChangesFailed &e)
{
    QJsonObject o = typed("changesFailed", e.session);
    o.insert(QLatin1String("statementIndex"), e.statementIndex);
    o.insert(QLatin1String("error"), toJson(e.error));
    return o;
}

QJsonObject toJson(const SchemaChanged &e)
{
    return typed("schemaChanged", e.session);
}

QJsonObject toJson(const SessionClosed &e)
{
    return typed("sessionClosed", e.session);
}

} // namespace

QJsonObject toJson(const Command &command)
{
    return std::visit([](const auto &c) { return toJson(c); }, command);
}

QJsonObject toJson(const Event &event)
{
    return std::visit([](const auto &e) { return toJson(e); }, event);
}

std::optional<Command> commandFromJson(const QJsonObject &o)
{
    const QString type = str(o, "type");
    const quint64 session = u64(o, "session");
    if (type == QLatin1String("openConnection"))
        return OpenConnection { QUuid::fromString(str(o, "connectionId")), str(o, "providerId"),
                                o.value(QLatin1String("values")).toObject().toVariantMap() };
    if (type == QLatin1String("runQuery"))
        return RunQuery { session, str(o, "sql"),
                          o.value(QLatin1String("parameters")).toArray().toVariantList(),
                          o.value(QLatin1String("fetchSize")).toInt(500) };
    if (type == QLatin1String("fetchMore"))
        return FetchMore { session, i64(o, "maxRows") };
    if (type == QLatin1String("listChildren"))
        return ListChildren { session, u64(o, "requestId"), pathFrom(o.value("parent"_L1)) };
    if (type == QLatin1String("describeTable"))
        return DescribeTable { session, u64(o, "requestId"), pathFrom(o.value("table"_L1)) };
    if (type == QLatin1String("applyChanges")) {
        ApplyChanges c;
        c.session = session;
        for (const QJsonValue &v : o.value(QLatin1String("statements")).toArray()) {
            const QJsonObject s = v.toObject();
            c.statements.push_back({ str(s, "sql"),
                                     s.value(QLatin1String("parameters")).toArray().toVariantList(),
                                     s.value(QLatin1String("expectOneRow")).toBool(true) });
        }
        return c;
    }
    if (type == QLatin1String("cancelOperation"))
        return CancelOperation { session };
    if (type == QLatin1String("closeSession"))
        return CloseSession { session };
    return std::nullopt;
}

std::optional<Event> eventFromJson(const QJsonObject &o)
{
    const QString type = str(o, "type");
    const quint64 session = u64(o, "session");
    const quint64 request = u64(o, "requestId");
    if (type == QLatin1String("sessionOpened"))
        return SessionOpened { session, ServerInfo { str(o, "product"), str(o, "version") } };
    if (type == QLatin1String("sessionFailed"))
        return SessionFailed { session, errorFrom(o.value("error"_L1)) };
    if (type == QLatin1String("queryStarted"))
        return QueryStarted { session };
    if (type == QLatin1String("columnsReady"))
        return ColumnsReady { session, stringsOf(o.value(QLatin1String("names"))) };
    if (type == QLatin1String("batchReceived"))
        return BatchReceived { session, i64(o, "rows") };
    if (type == QLatin1String("queryFinished")) {
        QueryFinished e;
        e.session = session;
        e.elapsedMs = i64(o, "elapsedMs");
        e.rowsFetched = i64(o, "rowsFetched");
        if (o.contains(QLatin1String("affectedRows")))
            e.affectedRows = i64(o, "affectedRows");
        e.notices = stringsOf(o.value(QLatin1String("notices")));
        e.atEnd = o.value(QLatin1String("atEnd")).toBool();
        return e;
    }
    if (type == QLatin1String("queryFailed"))
        return QueryFailed { session, errorFrom(o.value("error"_L1)) };
    if (type == QLatin1String("queryCancelled"))
        return QueryCancelled { session };
    if (type == QLatin1String("childrenListed")) {
        ChildrenListed e;
        e.session = session;
        e.requestId = request;
        e.parent = pathFrom(o.value("parent"_L1));
        for (const QJsonValue &v : o.value(QLatin1String("nodes")).toArray()) {
            const QJsonObject n = v.toObject();
            e.nodes.push_back({ pathFrom(n.value("path"_L1)), str(n, "name"),
                                n.value(QLatin1String("hasChildren")).toBool(), str(n, "detail") });
        }
        return e;
    }
    if (type == QLatin1String("childrenFailed"))
        return ChildrenFailed { session, request, pathFrom(o.value("parent"_L1)),
                                errorFrom(o.value("error"_L1)) };
    if (type == QLatin1String("tableDescribed")) {
        TableDescribed e;
        e.session = session;
        e.requestId = request;
        e.table = pathFrom(o.value("table"_L1));
        for (const QString &name : stringsOf(o.value(QLatin1String("columns")))) {
            ColumnDef c;
            c.name = name;
            e.details.columns.push_back(c);
        }
        if (o.contains(QLatin1String("primaryKey")))
            e.details.primaryKey = stringsOf(o.value(QLatin1String("primaryKey")));
        return e;
    }
    if (type == QLatin1String("describeFailed"))
        return DescribeFailed { session, request, pathFrom(o.value("table"_L1)),
                                errorFrom(o.value("error"_L1)) };
    if (type == QLatin1String("changesApplied"))
        return ChangesApplied { session, o.value(QLatin1String("statements")).toInt() };
    if (type == QLatin1String("changesFailed"))
        return ChangesFailed { session, o.value(QLatin1String("statementIndex")).toInt(-1),
                               errorFrom(o.value("error"_L1)) };
    if (type == QLatin1String("schemaChanged"))
        return SchemaChanged { session };
    if (type == QLatin1String("sessionClosed"))
        return SessionClosed { session };
    return std::nullopt;
}

SessionId sessionOf(const Command &command)
{
    return std::visit(
        [](const auto &c) -> SessionId {
            if constexpr (std::is_same_v<std::decay_t<decltype(c)>, OpenConnection>)
                return 0;
            else
                return c.session;
        },
        command);
}

SessionId sessionOf(const Event &event)
{
    return std::visit([](const auto &e) -> SessionId { return e.session; }, event);
}

} // namespace quarry::api
