#pragma once

#include <quarry/cancellation.h>
#include <quarry/change_set.h>
#include <quarry/provider_api.h>
#include <quarry/result.h>
#include <quarry/result_batch.h>

#include <QMetaType>
#include <QObject>
#include <QStringList>

#include <atomic>
#include <memory>
#include <optional>
#include <vector>

class QThread;

namespace quarry {

class SessionWorker;

struct ExecutionStats
{
    qint64 elapsedMs = 0; // accumulated over execute + fetchMore calls
    qint64 rowsFetched = 0; // accumulated rows streamed so far
    std::optional<qint64> affectedRows;
    QStringList notices;
    bool atEnd = false; // false: more rows can be requested with fetchMore()
};

// UI-thread facade over one IConnection that lives on its own worker thread.
// All methods are non-blocking; results arrive as queued signals. The connection is only
// touched on the worker thread, except IConnection::requestCancel() (see cancel()).
class Session : public QObject
{
    Q_OBJECT

public:
    explicit Session(std::unique_ptr<IConnection> connection, QObject *parent = nullptr);
    // Cancels the running operation, stops the thread and waits up to 5 s for it.
    ~Session() override;

public slots:
    void open();
    // Single statement. A running execute/fetchMore is cancelled first (it ends with
    // cancelled()). A pending open() is NOT cancelled: this statement runs after it, or fails
    // with "The connection is not open." if the open failed. Fetches the first `fetchSize` rows.
    void execute(const quarry::Statement &statement);
    // Next batch of the current result. Ignored while another operation is running.
    void fetchMore(qsizetype maxRows);
    // Direct children of `parent` (IConnection::children), for the lazy schema tree. Returns an
    // id > 0, unique per Session; the answer arrives as childrenReady/childrenFailed with it.
    // Queued in order with the other operations; does NOT cancel a running execute. Called before
    // open() finishes it runs after it; if the open failed (or never happened) it fails with
    // "The connection is not open.". cancel() and close() end every pending or running request
    // with childrenFailed(ErrorKind::Cancelled), exactly once per request.
    quint64 children(const quarry::ObjectPath &parent);
    // IConnection::describe(table): columns, indexes, foreign keys and primary key of one table or
    // view (H13 phase C; also the `shortcut:` of the structure tab). Same rules as children():
    // returns an id > 0 unique per Session, the answer arrives as described/describeFailed with
    // it, queued in order with the other operations (does NOT cancel a running execute), fails with
    // "The connection is not open." when there is no open connection, and cancel()/close() end
    // every pending or running request with describeFailed(ErrorKind::Cancelled), exactly once.
    quint64 describe(const quarry::ObjectPath &table);
    // begin -> each statement (executed and drained; affectedRows checked against expectOneRow)
    // -> commit, on the session thread. Any failure rolls back and ends with changesFailed(index
    // of the statement, error), or -1 for begin/commit/busy. cancel() or a newer execute() during
    // the apply rolls back and ends with changesFailed(index, ErrorKind::Cancelled). A busy
    // session (anything queued or running, including an unfinished open()) fails at once with -1
    // and nothing is touched. A result stream left open by a previous execute is closed.
    void applyChanges(std::vector<quarry::PlannedStatement> statements);
    // Manual transactions (H24). beginTransaction() opens one on the connection; from then on every
    // execute() runs inside it until commitTransaction() / rollbackTransaction(). Like children(),
    // they queue in order with the other operations and do NOT cancel a running execute. Each
    // ends with exactly one of transactionChanged (the new state) or transactionFailed (the state
    // does not change; begin twice, commit/rollback without a transaction, a closed connection or
    // a provider error). An open result stream is closed first: the engine cannot end a
    // transaction under a live cursor. A cancelled or failed statement leaves the transaction
    // open; PostgreSQL then refuses further statements until rollbackTransaction().
    // applyChanges() fails with -1 while a manual transaction is open (it has its own).
    void beginTransaction();
    void commitTransaction();
    void rollbackTransaction();
    // Cancels the tokens of all queued/running operations and, if something is running, calls
    // requestCancel() directly from the calling thread. Idle session: does nothing at all
    // (requestCancel() is not called, no signal is emitted).
    void cancel();
    // Cancels whatever is running, then closes the connection (emits closed()).
    void close();

signals:
    void opened(quarry::ServerInfo info);
    void started();
    void columnsReady(std::vector<quarry::ColumnInfo> columns);
    void batchReady(std::shared_ptr<const quarry::ResultBatch> batch);
    void finished(quarry::ExecutionStats stats);
    void failed(quarry::Error error);
    void cancelled();
    void closed();
    void childrenReady(quint64 requestId, quarry::ObjectPath parent,
                       std::vector<quarry::SchemaNode> nodes);
    void childrenFailed(quint64 requestId, quarry::ObjectPath parent, quarry::Error error);
    void described(quint64 requestId, quarry::ObjectPath table, quarry::TableDetails details);
    void describeFailed(quint64 requestId, quarry::ObjectPath table, quarry::Error error);
    void changesApplied(int statements);
    void changesFailed(int statementIndex, quarry::Error error);
    // `active`: a manual transaction is open; `statements`: how many statements ran in it so far
    // (also emitted after each statement that starts successfully).
    void transactionChanged(bool active, int statements);
    void transactionFailed(quarry::Error error);

private:
    template<typename F> void post(F &&task);

    QThread *m_thread = nullptr;
    SessionWorker *m_worker = nullptr; // lives on m_thread, deleted there
    IConnection *m_connection = nullptr; // owned by m_worker; only for requestCancel()
    CancellationSource m_openSource; // token of the latest open()
    CancellationSource m_execSource; // token of the latest execute()/fetchMore()
    CancellationSource m_metaSource; // shared by the children() requests since the last cancel()
    quint64 m_lastRequestId = 0;
    std::shared_ptr<std::atomic<bool>> m_execRunning; // execute/fetch is inside the provider
    std::shared_ptr<std::atomic<int>> m_inflight; // operations queued or running
};

} // namespace quarry

Q_DECLARE_METATYPE(quarry::Error)
Q_DECLARE_METATYPE(quarry::ServerInfo)
Q_DECLARE_METATYPE(quarry::ExecutionStats)
Q_DECLARE_METATYPE(std::vector<quarry::ColumnInfo>)
Q_DECLARE_METATYPE(std::shared_ptr<const quarry::ResultBatch>)
Q_DECLARE_METATYPE(quarry::Statement)
Q_DECLARE_METATYPE(quarry::ObjectPath)
Q_DECLARE_METATYPE(quarry::TableDetails)
Q_DECLARE_METATYPE(std::vector<quarry::SchemaNode>)
