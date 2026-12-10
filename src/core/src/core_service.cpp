#include <quarry/connection_profile.h>
#include <quarry/core_service.h>
#include <quarry/provider_registry.h>

#include <QCoreApplication>
#include <QPointer>

#include <type_traits>

namespace quarry {

namespace {

// shortcut: first keyword only; a DDL statement after a comment or inside a CTE is missed, so the
// schema cache goes stale until the next refresh. Improve with the SqlLexer when it matters.
bool looksLikeDdl(const QString &sql)
{
    const QString s = sql.trimmed();
    for (const char *keyword : { "CREATE", "ALTER", "DROP", "TRUNCATE", "RENAME" })
        if (s.startsWith(QLatin1String(keyword), Qt::CaseInsensitive))
            return true;
    return false;
}

} // namespace

CoreService::CoreService(ProviderRegistry *registry, QObject *parent)
    : QObject(parent)
    , m_registry(registry)
{
    qRegisterMetaType<quarry::api::Event>();
}

CoreService::~CoreService()
{
    // Sessions are children: ~QObject deletes them, and ~Session cancels and joins its thread.
    m_sessions.clear();
}

void CoreService::emitEvent(api::Event e)
{
    emit event(std::move(e));
}

quint64 CoreService::callerRequest(api::SessionId id, quint64 sessionRequest)
{
    const auto it = m_requests.find({ id, sessionRequest });
    if (it == m_requests.end())
        return sessionRequest; // a request that did not come through a command
    const quint64 caller = it.value();
    m_requests.erase(it);
    return caller;
}

void CoreService::forward(api::SessionId id, Session *s)
{
    using namespace api;
    auto opened = std::make_shared<bool>(false);
    connect(s, &Session::opened, this, [this, id, opened](const ServerInfo &info) {
        *opened = true;
        emitEvent(SessionOpened { id, info });
    });
    connect(s, &Session::started, this, [this, id] { emitEvent(QueryStarted { id }); });
    connect(s, &Session::columnsReady, this, [this, id](const std::vector<ColumnInfo> &columns) {
        QStringList names;
        for (const ColumnInfo &c : columns)
            names.append(c.name);
        emit columnsInfo(id, columns);
        emitEvent(ColumnsReady { id, names });
    });
    connect(s, &Session::batchReady, this,
            [this, id](const std::shared_ptr<const ResultBatch> &batch) {
                emit batchReady(id, batch);
                emitEvent(BatchReceived { id, batch ? batch->rowCount : 0 });
            });
    connect(s, &Session::finished, this, [this, id](const ExecutionStats &stats) {
        emitEvent(QueryFinished { id, stats.elapsedMs, stats.rowsFetched, stats.affectedRows,
                                  stats.notices, stats.atEnd });
    });
    connect(s, &Session::failed, this, [this, id, opened](const Error &error) {
        // A failure before the connection is open is an open failure, not a query failure.
        if (*opened)
            emitEvent(QueryFailed { id, error });
        else
            emitEvent(SessionFailed { id, error });
    });
    connect(s, &Session::cancelled, this, [this, id] { emitEvent(QueryCancelled { id }); });
    connect(s, &Session::childrenReady, this,
            [this, id](quint64 request, const ObjectPath &parent, std::vector<SchemaNode> nodes) {
                emitEvent(
                    ChildrenListed { id, callerRequest(id, request), parent, std::move(nodes) });
            });
    connect(s, &Session::childrenFailed, this,
            [this, id](quint64 request, const ObjectPath &parent, const Error &error) {
                emitEvent(ChildrenFailed { id, callerRequest(id, request), parent, error });
            });
    connect(s, &Session::described, this,
            [this, id](quint64 request, const ObjectPath &table, const TableDetails &details) {
                emitEvent(TableDescribed { id, callerRequest(id, request), table, details });
            });
    connect(s, &Session::describeFailed, this,
            [this, id](quint64 request, const ObjectPath &table, const Error &error) {
                emitEvent(DescribeFailed { id, callerRequest(id, request), table, error });
            });
    connect(s, &Session::changesApplied, this, [this, id](int count) {
        emitEvent(ChangesApplied { id, count });
        emitEvent(SchemaChanged { id });
    });
    connect(s, &Session::changesFailed, this, [this, id](int index, const Error &error) {
        emitEvent(ChangesFailed { id, index, error });
    });
    connect(s, &Session::closed, this, [this, id, s] {
        m_sessions.remove(id);
        for (auto it = m_requests.begin(); it != m_requests.end();)
            it = it.key().first == id ? m_requests.erase(it) : std::next(it);
        emitEvent(SessionClosed { id });
        s->deleteLater();
    });
}

// NOLINTBEGIN(clang-analyzer-cplusplus.NewDelete): QPointer false positive (openSession)
void CoreService::openSession(const api::OpenConnection &command, const Secrets &secrets,
                              QObject *context, Created created)
{
    ConnectionProfile profile;
    profile.id = command.connectionId;
    profile.providerId = command.providerId;
    profile.values = command.values;
    const api::SessionId id = ++m_lastId;
    const QPointer<QObject> guard(context);
    const bool hasContext = context != nullptr;

    auto finish = [this, id, profile, secrets, guard, hasContext,
                   created = std::move(created)](IDatabaseProvider *, const QString &) {
        if (hasContext && guard.isNull())
            return;
        auto connection = m_registry->createConnection(profile, secrets);
        if (!connection) {
            if (created)
                created(fail(connection.error()));
            emitEvent(api::SessionFailed { id, connection.error() });
            return;
        }
        auto *s = new Session(std::move(connection).value(), this);
        m_sessions.insert(id, s);
        forward(id, s);
        // Opened first: its answers are queued signals, so the caller still connects in time, and
        // requests it posts from `created` (children, ...) run after the open.
        s->open();
        if (created && !created(id)) {
            // The caller walked away. It may have taken the session over already
            // (detachSession), in which case it is theirs and not ours to close.
            if (Session *mine = m_sessions.take(id)) {
                mine->disconnect(this);
                connect(mine, &Session::closed, mine, &QObject::deleteLater);
                mine->close();
            }
        }
    };
    m_registry->loadAsync(profile.providerId, this, std::move(finish));
}
// NOLINTEND(clang-analyzer-cplusplus.NewDelete)

// NOLINTBEGIN(clang-analyzer-cplusplus.NewDelete): QPointer false positive (openSession)
void CoreService::dispatch(const api::Command &command)
{
    using namespace api;
    std::visit(
        [this](const auto &c) {
            using T = std::decay_t<decltype(c)>;
            if constexpr (std::is_same_v<T, OpenConnection>) {
                openSession(c, Secrets {});
                return;
            } else {
                Session *s = session(c.session);
                if (s == nullptr) {
                    // Nothing to talk to: answer like a session would that is not open.
                    const Error error { ErrorKind::Connection,
                                        QCoreApplication::translate("quarry::CoreService",
                                                                    "The connection is not open."),
                                        {},
                                        {},
                                        {} };
                    if constexpr (std::is_same_v<T, RunQuery>)
                        emitEvent(QueryFailed { c.session, error });
                    else if constexpr (std::is_same_v<T, ListChildren>)
                        emitEvent(ChildrenFailed { c.session, c.requestId, c.parent, error });
                    else if constexpr (std::is_same_v<T, DescribeTable>)
                        emitEvent(DescribeFailed { c.session, c.requestId, c.table, error });
                    else if constexpr (std::is_same_v<T, ApplyChanges>)
                        emitEvent(ChangesFailed { c.session, -1, error });
                    return;
                }
                if constexpr (std::is_same_v<T, RunQuery>) {
                    s->execute(Statement { c.sql, c.parameters, c.fetchSize });
                    if (looksLikeDdl(c.sql)) {
                        // Reported once the statement ends well, not when it is merely sent.
                        auto conn = std::make_shared<QMetaObject::Connection>();
                        *conn = connect(s, &Session::finished, this, [this, conn, id = c.session] {
                            QObject::disconnect(*conn);
                            emitEvent(SchemaChanged { id });
                        });
                        connect(s, &Session::failed, this, [conn] { QObject::disconnect(*conn); });
                    }
                } else if constexpr (std::is_same_v<T, FetchMore>) {
                    s->fetchMore(c.maxRows);
                } else if constexpr (std::is_same_v<T, ListChildren>) {
                    m_requests.insert({ c.session, s->children(c.parent) }, c.requestId);
                } else if constexpr (std::is_same_v<T, DescribeTable>) {
                    m_requests.insert({ c.session, s->describe(c.table) }, c.requestId);
                } else if constexpr (std::is_same_v<T, ApplyChanges>) {
                    std::vector<PlannedStatement> planned;
                    planned.reserve(c.statements.size());
                    int index = 0;
                    for (const PlannedChange &p : c.statements)
                        planned.push_back(PlannedStatement { Statement { p.sql, p.parameters, 500 },
                                                             index++, p.expectOneRow });
                    s->applyChanges(std::move(planned));
                } else if constexpr (std::is_same_v<T, CancelOperation>) {
                    s->cancel();
                } else if constexpr (std::is_same_v<T, CloseSession>) {
                    s->close();
                }
            }
        },
        command);
}
// NOLINTEND(clang-analyzer-cplusplus.NewDelete)

Session *CoreService::session(api::SessionId id) const
{
    return m_sessions.value(id, nullptr);
}

std::unique_ptr<Session> CoreService::detachSession(api::SessionId id)
{
    Session *s = m_sessions.take(id);
    if (s == nullptr)
        return nullptr;
    s->disconnect(this);
    s->setParent(nullptr);
    return std::unique_ptr<Session>(s);
}

} // namespace quarry
