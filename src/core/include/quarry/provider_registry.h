#pragma once

#include <quarry/connection_profile.h>
#include <quarry/provider_api.h>
#include <quarry/result.h>

#include <QObject>
#include <QPluginLoader>
#include <QString>
#include <QStringList>
#include <QVersionNumber>

#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <vector>

namespace quarry {

class KnownHostsStore;

struct ProviderEntry
{
    QString id;
    QString displayName;
    QVersionNumber version;
    int apiVersion = 0;
    QString filePath;
};

struct RejectedPlugin
{
    QString filePath;
    QString reason;
};

class ProviderRegistry
{
public:
    ProviderRegistry();
    ~ProviderRegistry();
    ProviderRegistry(const ProviderRegistry &) = delete;
    ProviderRegistry &operator=(const ProviderRegistry &) = delete;

    // The closed list of official drivers (engine ids). Only a file named
    // `quarry_provider_<id>` with `<id>` on the list is ever considered; anything else in the
    // plugin folder is ignored without being opened, so third-party drivers are not supported.
    static const QStringList &officialDrivers();

    // Test seam: replaces the list scan() accepts (default officialDrivers()). Call before scan().
    void setAllowedDrivers(const QStringList &ids);

    // Reads embedded metadata only; never loads a library. Replaces previous results.
    void scan(const QString &directory);

    const std::vector<ProviderEntry> &available() const { return m_available; }
    const std::vector<RejectedPlugin> &rejected() const { return m_rejected; }

    // Loads the plugin on first use and caches the provider. Returns nullptr on failure.
    IDatabaseProvider *provider(const QString &id, QString *errorMessage = nullptr);
    bool isLoaded(const QString &id) const;

    // Never waits for a plugin load: the provider when it is already loaded, nullptr otherwise.
    // For the UI thread, which must not wait for a library.
    IDatabaseProvider *loadedProvider(const QString &id) const;

    // Loads the plugin on a pool thread (once per engine; cached) and calls `done` on the thread
    // of `context` through a queued call (not at all if `context` dies first). With the provider
    // already loaded `done` runs at once, before this returns. `done` receives the provider or
    // nullptr plus the loader message. The registry must outlive the pending load.
    using LoadDone = std::function<void(IDatabaseProvider *, const QString &error)>;
    void loadAsync(const QString &id, QObject *context, LoadDone done);

    // Loads the plugin if needed and creates an unopened connection for the profile. With
    // ssh.enabled in the profile the connection is wrapped so it opens an SSH tunnel first.
    // Errors: NotFound (engine unavailable, detail = loader message), Internal (provider
    // returned no connection), Unsupported (SSH requested but the engine has no Capability::Ssh),
    // Connection (the SSH settings are incomplete).
    Result<std::unique_ptr<IConnection>> createConnection(const ConnectionProfile &profile,
                                                          const Secrets &secrets);

    // Trusted SSH host keys, shared by the tunnels this registry creates and by the app's
    // SshHostKeyChecker. Without setKnownHosts() a store on KnownHostsStore::defaultPath() is
    // created on first use. Not thread-safe: call from the thread that owns the registry.
    void setKnownHosts(std::shared_ptr<KnownHostsStore> store);
    std::shared_ptr<KnownHostsStore> knownHosts();

    static QString defaultPluginDirectory();

private:
    struct Slot
    {
        std::unique_ptr<QPluginLoader> loader;
        // Declared after the loader so it is destroyed first.
        std::unique_ptr<IDatabaseProvider> provider;
    };

    void clear();
    IDatabaseProvider *providerLocked(const QString &id, QString *errorMessage);

    // Guards m_slots: plugins are loaded from pool threads (loadAsync) and read from the UI.
    std::atomic<int> m_pendingLoads { 0 }; // loadAsync() tasks not finished
    mutable std::mutex m_mutex;
    // The providers already loaded, behind a lock that is never held while a library loads.
    mutable std::mutex m_loadedMutex;
    std::map<QString, IDatabaseProvider *> m_loaded;
    std::vector<ProviderEntry> m_available;
    std::vector<RejectedPlugin> m_rejected;
    std::map<QString, Slot> m_slots;
    std::shared_ptr<KnownHostsStore> m_knownHosts;
    QStringList m_allowed;
};

} // namespace quarry
