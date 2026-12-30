#pragma once

#include <quarry/connection_profile.h>
#include <quarry/result.h>
#include <quarry/result_batch.h>
#include <quarry/session.h>

#include <QList>
#include <QMetaObject>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

#include <memory>
#include <optional>

namespace quarry::ui {

class ConnectionController;

// The session manager (H32): the sessions of a server and "Terminate". It runs the statements of
// the dialect (ISqlDialect::serverSessions / terminateSession) on the tree's metadata session. The
// "own" sessions of the list are that one and every other this instance of the app has open (query
// tabs included, see own_sessions.h). Reading changes nothing on the server; terminate() is the
// only call that does, and it checks the confirmation itself (the name of a production connection)
// and refuses the own sessions. One connection at a time: the dialog's.
//
// Declare it after the ConnectionController, like StructureController.
class SessionsController : public QObject
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(quarry::ui::ConnectionController *connections READ connections WRITE setConnections
                   NOTIFY connectionsChanged FINAL)
    Q_PROPERTY(QString connectionName READ connectionName NOTIFY changed FINAL)
    Q_PROPERTY(bool production READ production NOTIFY changed FINAL)
    // [{id, user, database, client, application, state, duration, query, blockedBy, own, start}],
    // all text but `own`; `duration` is ready to show.
    Q_PROPERTY(QVariantList sessions READ sessions NOTIFY changed FINAL)
    // Reading the list or ending a session.
    Q_PROPERTY(bool busy READ busy NOTIFY changed FINAL)
    // The server only gave part of the detail (its account lacks a privilege).
    Q_PROPERTY(bool limited READ limited NOTIFY changed FINAL)
    // There are more sessions than kMaxSessions.
    Q_PROPERTY(bool truncated READ truncated NOTIFY changed FINAL)
    Q_PROPERTY(QString errorTitle READ errorTitle NOTIFY changed FINAL)
    Q_PROPERTY(QString errorMessage READ errorMessage NOTIFY changed FINAL)
    Q_PROPERTY(QString errorDetail READ errorDetail NOTIFY changed FINAL)

public:
    static constexpr int kMaxSessions = 5000;
    // The engines end a session a moment after they are told to: the list is read again then.
    static constexpr int kSettleMs = 500;

    explicit SessionsController(QObject *parent = nullptr);

    ConnectionController *connections() const { return m_connections; }
    void setConnections(ConnectionController *connections);
    QString connectionName() const;
    bool production() const;
    QVariantList sessions() const { return m_sessions; }
    bool busy() const { return m_task != Task::None || m_settle.isActive(); }
    bool limited() const { return m_limited; }
    bool truncated() const { return m_truncated; }
    QString errorTitle() const { return m_errorTitle; }
    QString errorMessage() const { return m_error.message; }
    QString errorDetail() const { return m_error.detail; }

    // The connection is open in the tree and its engine can list sessions.
    Q_INVOKABLE bool available(const QString &connectionId) const;
    // Starts on a connection and reads its sessions.
    Q_INVOKABLE void open(const QString &connectionId);
    Q_INVOKABLE void refresh();
    // Ends a session of the list. `typedName` is the confirmation of a production connection: its
    // exact name. False when nothing was sent: the own session, a wrong name, an unknown id, busy.
    Q_INVOKABLE bool terminate(const QString &sessionId, const QString &typedName);
    // Drops the list. A session that is being ended is still ended, and announced.
    Q_INVOKABLE void close();

signals:
    void connectionsChanged();
    void changed();
    void announcement(const QString &text, bool assertive);

private:
    enum class Task { None, List, Terminate };

    std::optional<ConnectionProfile> profile() const;
    const ISqlDialect *dialectOf(const QString &connectionId) const;
    void readList(qsizetype query);
    void run(Task task, const QString &sql);
    void endTask();
    void onBatch(const ResultBatch &batch);
    void onFinished(bool atEnd);
    void onFailed(const Error &error);
    void fail(Task task, const Error &error);

    ConnectionController *m_connections = nullptr;
    QString m_connectionId; // "" = closed
    QVariantList m_sessions;
    bool m_limited = false;
    bool m_truncated = false;
    QString m_errorTitle;
    Error m_error;
    QTimer m_settle;

    Task m_task = Task::None;
    QList<QMetaObject::Connection> m_links; // to the session, while a task runs
    bool m_started = false; // the session is shared: only what follows our `started` is ours
    qsizetype m_columns = 0;
    qsizetype m_query = 0; // which of serverSessions() is running
    QVariantList m_rows; // List: what has arrived so far
    bool m_ended = false; // Terminate: the first cell was true
    QString m_target; // Terminate: the id of the session
};

} // namespace quarry::ui
