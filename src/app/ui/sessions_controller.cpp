#include "sessions_controller.h"

#include "connection_controller.h"
#include "schema_tree_model.h"

#include <quarry/cell_formatter.h>
#include <quarry/own_sessions.h>
#include <quarry/provider_api.h>

#include <algorithm>
#include <array>

namespace quarry::ui {

namespace {

// What PostgreSQL answers as the query of a session of a role this account may not read.
constexpr QLatin1StringView kHiddenQuery { "<insufficient privilege>" };

// The columns of ISqlDialect::serverSessions(), in order.
constexpr std::array kColumns { "id",       "user",  "database",  "client", "application", "state",
                                "duration", "query", "blockedBy", "own",    "start" };

Error makeError(ErrorKind kind, const QString &message)
{
    return Error { kind, message, {}, {}, {} };
}

// "" when the server did not say.
QString durationText(const QString &seconds)
{
    bool ok = false;
    const qint64 s = std::max<qint64>(0, seconds.toLongLong(&ok));
    if (!ok)
        return {};
    if (s < 60)
        return SessionsController::tr("%1 s").arg(s);
    if (s < 3600)
        return SessionsController::tr("%1 min %2 s").arg(s / 60).arg(s % 60);
    return SessionsController::tr("%1 h %2 min").arg(s / 3600).arg(s % 3600 / 60);
}

bool isTrue(const QString &cell)
{
    return cell == QLatin1String("true") || cell == QLatin1String("1");
}

} // namespace

SessionsController::SessionsController(QObject *parent)
    : QObject(parent)
{
    m_settle.setSingleShot(true);
    m_settle.setInterval(kSettleMs);
    connect(&m_settle, &QTimer::timeout, this, &SessionsController::refresh);
}

void SessionsController::setConnections(ConnectionController *connections)
{
    if (connections == m_connections)
        return;
    m_connections = connections;
    if (m_connections != nullptr)
        connect(m_connections, &QObject::destroyed, this, [this] { m_connections = nullptr; });
    emit connectionsChanged();
}

std::optional<ConnectionProfile> SessionsController::profile() const
{
    if (m_connections == nullptr || m_connectionId.isEmpty())
        return std::nullopt;
    return m_connections->model()->profile(QUuid::fromString(m_connectionId));
}

QString SessionsController::connectionName() const
{
    const auto p = profile();
    return p ? p->name : QString();
}

bool SessionsController::production() const
{
    const auto p = profile();
    return p && p->production;
}

const ISqlDialect *SessionsController::dialectOf(const QString &connectionId) const
{
    if (m_connections == nullptr || connectionId.isEmpty())
        return nullptr;
    const auto p = m_connections->model()->profile(QUuid::fromString(connectionId));
    if (!p)
        return nullptr;
    // Loaded already for an open connection.
    const IDatabaseProvider *provider = m_connections->registry().loadedProvider(p->providerId);
    return provider != nullptr ? &provider->dialect() : nullptr;
}

bool SessionsController::available(const QString &connectionId) const
{
    const ISqlDialect *dialect = dialectOf(connectionId);
    return dialect != nullptr && m_connections->tree()->isConnected(connectionId)
        && !dialect->serverSessions().isEmpty();
}

// ---- commands ----------------------------------------------------------------------------------

void SessionsController::open(const QString &connectionId)
{
    close();
    m_connectionId = connectionId;
    refresh();
}

void SessionsController::close()
{
    m_connectionId.clear();
    m_settle.stop();
    if (m_task == Task::List)
        endTask();
    m_sessions.clear();
    m_limited = false;
    m_truncated = false;
    m_errorTitle.clear();
    m_error = {};
    emit changed();
}

void SessionsController::refresh()
{
    if (m_task != Task::None || m_connectionId.isEmpty())
        return;
    m_settle.stop();
    readList(0);
}

void SessionsController::readList(qsizetype query)
{
    const ISqlDialect *dialect = dialectOf(m_connectionId);
    const QStringList queries = dialect != nullptr ? dialect->serverSessions() : QStringList();
    m_query = query;
    if (query < queries.size())
        run(Task::List, queries.at(query));
    else
        fail(Task::List,
             makeError(ErrorKind::Unsupported,
                       tr("The sessions of this connection cannot be listed.")));
}

bool SessionsController::terminate(const QString &sessionId, const QString &typedName)
{
    const auto p = profile();
    const ISqlDialect *dialect = dialectOf(m_connectionId);
    if (!p || dialect == nullptr || busy() || (p->production && typedName != p->name))
        return false;
    const auto it = std::ranges::find_if(std::as_const(m_sessions), [&](const QVariant &row) {
        return row.toMap().value(QStringLiteral("id")).toString() == sessionId;
    });
    if (it == m_sessions.cend())
        return false;
    const QVariantMap row = it->toMap();
    const QString sql
        = dialect->terminateSession(sessionId, row.value(QStringLiteral("start")).toString());
    // Asked again: the app may have opened that session since the list was read.
    if (sql.isEmpty() || row.value(QStringLiteral("own")).toBool()
        || isOwnSession(p->providerId, sessionId, row.value(QStringLiteral("start")).toString()))
        return false;
    m_target = sessionId;
    run(Task::Terminate, sql);
    return true;
}

// ---- running on the metadata session -----------------------------------------------------------

void SessionsController::run(Task task, const QString &sql)
{
    Session *session = m_connections->tree()->metadataSession(m_connectionId);
    if (session == nullptr) {
        fail(task,
             makeError(ErrorKind::Connection,
                       tr("The connection is not open. Connect to it in the tree and try again.")));
        return;
    }
    m_task = task;
    m_started = false;
    m_columns = 0;
    m_rows.clear();
    m_ended = false;
    m_errorTitle.clear();
    m_error = {};
    m_links = {
        connect(session, &Session::started, this, [this] { m_started = true; }),
        connect(session, &Session::columnsReady, this,
                [this](const std::vector<ColumnInfo> &columns) {
                    if (m_started)
                        m_columns = static_cast<qsizetype>(columns.size());
                }),
        connect(session, &Session::batchReady, this,
                [this](const std::shared_ptr<const ResultBatch> &batch) {
                    if (m_started && batch)
                        onBatch(*batch);
                }),
        connect(session, &Session::finished, this,
                [this](const ExecutionStats &stats) {
                    if (m_started)
                        onFinished(stats.atEnd);
                }),
        connect(session, &Session::failed, this,
                [this](const Error &error) {
                    if (m_started)
                        onFailed(error);
                }),
        connect(session, &Session::cancelled, this,
                [this] {
                    if (m_started)
                        onFailed(makeError(ErrorKind::Cancelled,
                                           tr("The connection was busy with something else. Try "
                                              "again.")));
                }),
        // Queued: at exit the session dies inside the destructor of the ConnectionController.
        connect(
            session, &QObject::destroyed, this,
            [this] {
                if (m_task != Task::None)
                    onFailed(makeError(ErrorKind::Connection,
                                       tr("The connection was closed before the server "
                                          "answered.")));
            },
            Qt::QueuedConnection),
    };
    session->execute(Statement { sql, {}, kMaxSessions });
    emit changed();
}

void SessionsController::endTask()
{
    for (const QMetaObject::Connection &link : std::as_const(m_links))
        disconnect(link);
    m_links.clear();
    m_task = Task::None;
}

void SessionsController::onBatch(const ResultBatch &batch)
{
    if (batch.rowCount < 1 || batch.columns.empty())
        return;
    if (m_task == Task::Terminate) {
        m_ended = isTrue(CellFormatter::copy(batch.columns.front(), 0));
        return;
    }
    const auto p = profile();
    if (!p || batch.columns.size() != kColumns.size())
        return;
    for (qsizetype r = 0; r < batch.rowCount; ++r) {
        QVariantMap row;
        for (std::size_t c = 0; c < kColumns.size(); ++c)
            row.insert(QLatin1String(kColumns.at(c)), CellFormatter::copy(batch.columns.at(c), r));
        QVariant &duration = row[QStringLiteral("duration")];
        duration = durationText(duration.toString());
        QVariant &own = row[QStringLiteral("own")];
        own = isTrue(own.toString())
            || isOwnSession(p->providerId, row.value(QStringLiteral("id")).toString(),
                            row.value(QStringLiteral("start")).toString());
        m_rows.append(row);
    }
}

void SessionsController::onFinished(bool atEnd)
{
    const Task task = m_task;
    if (task == Task::List && m_columns != static_cast<qsizetype>(kColumns.size())) {
        m_started = false; // the end of a statement that ran before ours
        return;
    }
    endTask();
    if (task == Task::Terminate) {
        const bool gone = m_columns > 0 && !m_ended;
        if (!m_connectionId.isEmpty())
            m_settle.start();
        emit changed();
        emit announcement(gone ? tr("Session %1 had already ended.").arg(m_target)
                               : tr("Session %1 was terminated.").arg(m_target),
                          false);
        return;
    }
    const ISqlDialect *dialect = dialectOf(m_connectionId);
    const qsizetype queries = dialect != nullptr ? dialect->serverSessions().size() : 0;
    m_sessions = std::exchange(m_rows, {});
    m_limited = (queries > 1 && m_query == queries - 1)
        || std::ranges::any_of(std::as_const(m_sessions), [](const QVariant &row) {
                    return row.toMap().value(QStringLiteral("query")).toString() == kHiddenQuery;
                });
    m_truncated = !atEnd;
    emit changed();
    const auto blocked = std::ranges::count_if(std::as_const(m_sessions), [](const QVariant &row) {
        return !row.toMap().value(QStringLiteral("blockedBy")).toString().isEmpty();
    });
    QString text = tr("%n session(s)", nullptr, static_cast<int>(m_sessions.size()));
    if (blocked > 0)
        text += QLatin1String(", ") + tr("%n blocked", nullptr, static_cast<int>(blocked));
    emit announcement(text, false);
}

void SessionsController::onFailed(const Error &error)
{
    const Task task = m_task;
    endTask();
    const ISqlDialect *dialect = dialectOf(m_connectionId);
    const bool lost = error.kind == ErrorKind::Connection || error.kind == ErrorKind::Cancelled;
    if (task == Task::List && !lost && dialect != nullptr
        && m_query + 1 < dialect->serverSessions().size()) {
        readList(m_query + 1); // an older server or a missing privilege: the next best statement
        return;
    }
    // MySQL and MariaDB answer the end of a session that is gone with an error.
    if (task == Task::Terminate && error.kind == ErrorKind::NotFound) {
        if (!m_connectionId.isEmpty())
            m_settle.start();
        emit changed();
        emit announcement(tr("Session %1 had already ended.").arg(m_target), false);
        return;
    }
    Error shown = error;
    if (task == Task::Terminate && error.kind == ErrorKind::Permission)
        shown.message = tr("Your account is not allowed to terminate this session.");
    fail(task, shown);
}

void SessionsController::fail(Task task, const Error &error)
{
    m_errorTitle = task == Task::Terminate ? tr("Session %1 was not terminated").arg(m_target)
                                           : tr("The sessions could not be read");
    m_error = error;
    emit changed();
    emit announcement(m_errorTitle + QLatin1String(". ") + error.message, true);
}

} // namespace quarry::ui
