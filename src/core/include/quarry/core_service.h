#pragma once

#include <quarry/core_api.h>
#include <quarry/provider_api.h>
#include <quarry/result_batch.h>
#include <quarry/session.h>

#include <QHash>
#include <QObject>
#include <QPair>

#include <functional>
#include <memory>
#include <vector>

namespace quarry {

class ProviderRegistry;

// The front door of core for the UI (ARCHITECTURE.md section 2): commands in through dispatch(),
// events out through event(). It owns the sessions, so the UI never creates or touches an
// IConnection. UI thread only; everything it starts runs on session threads and answers with
// queued signals.
class CoreService : public QObject
{
    Q_OBJECT

public:
    // `registry` is not owned and must outlive the service.
    explicit CoreService(ProviderRegistry *registry, QObject *parent = nullptr);
    // Closes every session that is still open (each waits for its thread, see ~Session()).
    ~CoreService() override;

    // Runs a command. OpenConnection through here has no secrets (engines without a password);
    // use openSession() when the profile has any.
    void dispatch(const api::Command &command);

    // OpenConnection with secrets. The plugin loads on a pool thread; `created` runs on the thread
    // of `context` with the new session id, or with the error when it could not be created, and
    // the session is already opening (its answers are queued, so connect to session(id) inside
    // `created`). `created` returns false when the caller no longer wants the session (it was
    // cancelled while the plugin loaded): the session is then closed, unless `created` took it
    // over with detachSession(). Without `created` only the events
    // report the outcome. Secrets are never serialized. If `context` dies first, nothing happens.
    using Created = std::function<bool(const Result<api::SessionId> &)>;
    void openSession(const api::OpenConnection &command, const Secrets &secrets,
                     QObject *context = nullptr, Created created = {});

    // In-process handle for the consumers that stream results (batches are not events). Owned by
    // the service; nullptr when the id is unknown or already closed.
    Session *session(api::SessionId id) const;

    // Hands a session over to the caller, who then owns and closes it (the exporter does). The
    // service stops reporting it. Null when unknown.
    std::unique_ptr<Session> detachSession(api::SessionId id);

signals:
    void event(quarry::api::Event event);
    // Bulk data of a running query, in-process only.
    void columnsInfo(quint64 session, std::vector<quarry::ColumnInfo> columns);
    void batchReady(quint64 session, std::shared_ptr<const quarry::ResultBatch> batch);

private:
    void forward(api::SessionId id, Session *session);
    quint64 callerRequest(api::SessionId id, quint64 sessionRequest);
    void emitEvent(api::Event e);

    ProviderRegistry *m_registry;
    api::SessionId m_lastId = 0;
    QHash<api::SessionId, Session *> m_sessions;
    // Session request id -> the id the caller chose in ListChildren/DescribeTable.
    QHash<QPair<api::SessionId, quint64>, quint64> m_requests;
};

} // namespace quarry

Q_DECLARE_METATYPE(quarry::api::Event)
