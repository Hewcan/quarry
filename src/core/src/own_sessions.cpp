#include <quarry/own_sessions.h>

#include <algorithm>
#include <mutex>
#include <utility>
#include <vector>

namespace quarry {

namespace {

struct Entry
{
    const IConnection *owner;
    QString providerId;
    QString id;
    QString start;
};

struct Registry
{
    std::mutex mutex;
    std::vector<Entry> entries;
};

Registry &registry()
{
    static Registry r;
    return r;
}

void forget(const IConnection *owner)
{
    Registry &r = registry();
    const std::lock_guard lock(r.mutex);
    std::erase_if(r.entries, [owner](const Entry &e) { return e.owner == owner; });
}

class TrackedConnection final : public IConnection
{
public:
    TrackedConnection(QString providerId, std::unique_ptr<IConnection> inner)
        : m_providerId(std::move(providerId))
        , m_inner(std::move(inner))
    { }
    ~TrackedConnection() override { forget(this); }
    TrackedConnection(const TrackedConnection &) = delete;
    TrackedConnection &operator=(const TrackedConnection &) = delete;
    TrackedConnection(TrackedConnection &&) = delete;
    TrackedConnection &operator=(TrackedConnection &&) = delete;

    Result<ServerInfo> open(const CancellationToken &token) override
    {
        forget(this);
        auto info = m_inner->open(token);
        if (info && !info->sessionId.isEmpty()) {
            Registry &r = registry();
            const std::lock_guard lock(r.mutex);
            r.entries.push_back({ this, m_providerId, info->sessionId, info->sessionStart });
        }
        return info;
    }
    void close() override
    {
        m_inner->close();
        forget(this);
    }
    bool isOpen() const override { return m_inner->isOpen(); }
    Result<std::vector<SchemaNode>> children(const ObjectPath &parent,
                                             const CancellationToken &token) override
    {
        return m_inner->children(parent, token);
    }
    Result<TableDetails> describe(const ObjectPath &object, const CancellationToken &token) override
    {
        return m_inner->describe(object, token);
    }
    Result<std::unique_ptr<IResultStream>> execute(const Statement &statement,
                                                   const CancellationToken &token) override
    {
        return m_inner->execute(statement, token);
    }
    void requestCancel() override { m_inner->requestCancel(); }
    Result<void> begin() override { return m_inner->begin(); }
    Result<void> commit() override { return m_inner->commit(); }
    Result<void> rollback() override { return m_inner->rollback(); }

private:
    QString m_providerId;
    std::unique_ptr<IConnection> m_inner;
};

} // namespace

std::unique_ptr<IConnection> trackOwnSession(const QString &providerId,
                                             std::unique_ptr<IConnection> connection)
{
    return std::make_unique<TrackedConnection>(providerId, std::move(connection));
}

bool isOwnSession(const QString &providerId, const QString &id, const QString &start)
{
    Registry &r = registry();
    const std::lock_guard lock(r.mutex);
    return std::ranges::any_of(r.entries, [&](const Entry &e) {
        return e.providerId == providerId && e.id == id
            && (e.start.isEmpty() || start.isEmpty() || e.start == start);
    });
}

} // namespace quarry
