#include "ssh_tunnelled_connection.h"

#include <quarry/own_sessions.h>
#include <quarry/provider_registry.h>
#include <quarry/ssh_host_key.h>
#include <quarry/ssh_tunnel_config.h>

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonObject>
#include <QLibrary>
#include <QLoggingCategory>
#include <QPointer>
#include <QThread>
#include <QThreadPool>

#include <algorithm>

namespace quarry {

Q_LOGGING_CATEGORY(lcRegistry, "quarry.registry")

const QStringList &ProviderRegistry::officialDrivers()
{
    static const QStringList kDrivers { QStringLiteral("sqlite"), QStringLiteral("postgres"),
                                        QStringLiteral("mysql"), QStringLiteral("mssql"),
                                        QStringLiteral("odbc") };
    return kDrivers;
}

ProviderRegistry::ProviderRegistry()
    : m_allowed(officialDrivers())
{ }

void ProviderRegistry::setAllowedDrivers(const QStringList &ids)
{
    const std::lock_guard lock(m_mutex);
    m_allowed = ids;
}

ProviderRegistry::~ProviderRegistry()
{
    // A pool thread still loading a plugin uses this registry.
    while (m_pendingLoads.load() > 0)
        QThread::msleep(1);
    clear();
}

void ProviderRegistry::clear()
{
    const std::lock_guard lock(m_mutex);
    {
        const std::lock_guard loaded(m_loadedMutex);
        m_loaded.clear();
    }
    // Instances must die before their loader unloads the library that holds their vtable.
    for (auto &entry : m_slots)
        entry.second.provider.reset();
    m_slots.clear();
    m_available.clear();
    m_rejected.clear();
}

void ProviderRegistry::scan(const QString &directory)
{
    clear();

    const std::lock_guard lock(m_mutex);
    const QDir dir(directory);
    // NoSymLinks: an official driver is a real file in this folder, never a link to something else.
    const QFileInfoList files = dir.entryInfoList(QDir::Files | QDir::NoSymLinks, QDir::Name);
    const QString prefix = QStringLiteral("quarry_provider_");
    for (const QFileInfo &file : files) {
        const QString path = file.absoluteFilePath();
        if (!QLibrary::isLibrary(path))
            continue;

        // Closed list: the file name must be quarry_provider_<official id>.
        const QString base = file.completeBaseName();
        const QString expectedId = base.startsWith(prefix) ? base.mid(prefix.size()) : QString();
        if (expectedId.isEmpty() || !m_allowed.contains(expectedId) || file.isSymLink()) {
            qCDebug(lcRegistry).noquote() << "Ignored non-official library" << path;
            continue;
        }

        auto reject = [&](const QString &reason) {
            qWarning(lcRegistry).noquote() << "Rejected plugin" << path << ":" << reason;
            m_rejected.push_back({ path, reason });
        };

        auto loader = std::make_unique<QPluginLoader>(path);
        const QJsonObject root = loader->metaData();
        if (root.isEmpty()) {
            reject(QStringLiteral("The file is not a Qt plugin or has no embedded metadata."));
            continue;
        }
        const QString iid = root.value(QLatin1String("IID")).toString();
        if (iid != QLatin1String(QUARRY_PROVIDER_IID)) {
            reject(QStringLiteral("Unexpected plugin interface \"%1\"; the API version is "
                                  "incompatible or this is not a Quarry provider.")
                       .arg(iid));
            continue;
        }
        const QJsonObject meta = root.value(QLatin1String("MetaData")).toObject();
        const int apiVersion = meta.value(QLatin1String("apiVersion")).toInt(-1);
        if (apiVersion != kProviderApiVersion) {
            reject(QStringLiteral("Unsupported API version %1; this build requires version %2.")
                       .arg(apiVersion)
                       .arg(kProviderApiVersion));
            continue;
        }
        const QString id = meta.value(QLatin1String("id")).toString();
        const QString name = meta.value(QLatin1String("name")).toString();
        if (id.isEmpty() || name.isEmpty()) {
            reject(QStringLiteral("The plugin metadata is missing \"id\" or \"name\"."));
            continue;
        }
        // The declared id must be the one the file name was allowed under: a library with an
        // official name cannot claim another engine's id.
        if (id != expectedId) {
            reject(QStringLiteral("The plugin id \"%1\" does not match its file name.").arg(id));
            continue;
        }
        if (m_slots.count(id) != 0) {
            reject(
                QStringLiteral("Duplicate provider id \"%1\"; an earlier plugin already uses it.")
                    .arg(id));
            continue;
        }

        const QString version = meta.value(QLatin1String("version")).toString();
        m_available.push_back({ id, name, QVersionNumber::fromString(version), apiVersion, path });
        m_slots[id].loader = std::move(loader);
    }

    std::sort(m_available.begin(), m_available.end(),
              [](const ProviderEntry &a, const ProviderEntry &b) {
                  return a.displayName.compare(b.displayName, Qt::CaseInsensitive) < 0;
              });
}

IDatabaseProvider *ProviderRegistry::provider(const QString &id, QString *errorMessage)
{
    const std::lock_guard lock(m_mutex);
    return providerLocked(id, errorMessage);
}

IDatabaseProvider *ProviderRegistry::providerLocked(const QString &id, QString *errorMessage)
{
    auto fail = [&](const QString &message) -> IDatabaseProvider * {
        if (errorMessage)
            *errorMessage = message;
        return nullptr;
    };

    const auto it = m_slots.find(id);
    if (it == m_slots.end())
        return fail(QStringLiteral("No compatible provider with id \"%1\" is available.").arg(id));

    Slot &slot = it->second;
    if (slot.provider)
        return slot.provider.get();

    // Nothing a driver does while loading may take the application down: a failure only marks
    // this engine as unavailable.
    QObject *instance = nullptr;
    try {
        instance = slot.loader->instance();
    } catch (...) {
        return fail(QStringLiteral("The provider plugin threw an exception while loading."));
    }
    if (!instance)
        return fail(QStringLiteral("Could not load the provider plugin: %1")
                        .arg(slot.loader->errorString()));
    auto *plugin = qobject_cast<IProviderPlugin *>(instance);
    if (!plugin)
        return fail(QStringLiteral("The plugin does not implement the provider interface."));

    // A pool thread may end soon: hand the plugin object to the application's thread so it does
    // not stay owned by a thread that no longer exists.
    if (QCoreApplication::instance()
        && instance->thread() != QCoreApplication::instance()->thread())
        instance->moveToThread(QCoreApplication::instance()->thread());

    try {
        slot.provider = plugin->createProvider();
    } catch (...) {
        return fail(QStringLiteral("The provider plugin threw an exception on start-up."));
    }
    if (!slot.provider)
        return fail(QStringLiteral("The plugin failed to create its provider."));
    {
        const std::lock_guard loaded(m_loadedMutex);
        m_loaded[id] = slot.provider.get();
    }
    return slot.provider.get();
}

bool ProviderRegistry::isLoaded(const QString &id) const
{
    const std::lock_guard lock(m_mutex);
    const auto it = m_slots.find(id);
    return it != m_slots.end() && it->second.provider != nullptr;
}

IDatabaseProvider *ProviderRegistry::loadedProvider(const QString &id) const
{
    const std::lock_guard lock(m_loadedMutex);
    const auto it = m_loaded.find(id);
    return it != m_loaded.end() ? it->second : nullptr;
}

void ProviderRegistry::loadAsync(const QString &id, QObject *context, LoadDone done)
{
    if (IDatabaseProvider *ready = loadedProvider(id)) {
        done(ready, {});
        return;
    }
    // QPointer: the context may be destroyed while the library loads.
    ++m_pendingLoads;
    QThreadPool::globalInstance()->start([this, id, context = QPointer<QObject>(context),
                                          done = std::move(done)]() mutable {
        QString message;
        IDatabaseProvider *found = provider(id, &message);
        if (!context.isNull())
            QMetaObject::invokeMethod(
                context.data(), [found, message, done = std::move(done)] { done(found, message); },
                Qt::QueuedConnection);
        --m_pendingLoads;
    });
}

Result<std::unique_ptr<IConnection>>
ProviderRegistry::createConnection(const ConnectionProfile &profile, const Secrets &secrets)
{
    // Not a QObject: literal translate() calls (lupdate-visible) with the context that
    // ConnectionTester used before the extraction.
    QString message;
    IDatabaseProvider *found = provider(profile.providerId, &message);
    if (!found)
        return fail(Error { ErrorKind::NotFound,
                            QCoreApplication::translate("quarry::ConnectionTester",
                                                        "This database engine is not available."),
                            message,
                            {},
                            {} });
    ConnectionConfig config;
    config.id = profile.id;
    config.values = profile.values;

    const SshTunnelConfig tunnel = SshTunnelConfig::fromValues(profile.values);
    if (tunnel.enabled) {
        if (!found->info().caps.testFlag(Capability::Ssh))
            return fail(Error { ErrorKind::Unsupported,
                                QCoreApplication::translate("quarry::SshTunnel",
                                                            "This database engine cannot connect "
                                                            "through an SSH tunnel."),
                                QCoreApplication::translate("quarry::SshTunnel",
                                                            "The provider \"%1\" does not have the "
                                                            "SSH capability.")
                                    .arg(profile.providerId),
                                {},
                                {} });
        const QString problem = tunnel.validationProblem();
        if (!problem.isEmpty())
            return fail(Error { ErrorKind::Connection, problem, {}, {}, {} });
        return trackOwnSession(profile.providerId,
                               std::make_unique<SshTunnelledConnection>(
                                   found, std::move(config), secrets, tunnel, knownHosts()));
    }
    std::unique_ptr<IConnection> connection;
    try {
        connection = found->createConnection(config, secrets);
    } catch (...) {
        connection.reset();
    }
    if (!connection)
        return fail(
            Error { ErrorKind::Internal,
                    QCoreApplication::translate("quarry::ConnectionTester",
                                                "Could not prepare the connection."),
                    QCoreApplication::translate("quarry::ConnectionTester",
                                                "The provider \"%1\" returned no connection.")
                        .arg(profile.providerId),
                    {},
                    {} });
    return trackOwnSession(profile.providerId, std::move(connection));
}

void ProviderRegistry::setKnownHosts(std::shared_ptr<KnownHostsStore> store)
{
    m_knownHosts = std::move(store);
}

std::shared_ptr<KnownHostsStore> ProviderRegistry::knownHosts()
{
    if (!m_knownHosts)
        m_knownHosts = std::make_shared<KnownHostsStore>(KnownHostsStore::defaultPath());
    return m_knownHosts;
}

QString ProviderRegistry::defaultPluginDirectory()
{
    const QString exeDir = QCoreApplication::applicationDirPath();
#ifdef Q_OS_MACOS
    if (exeDir.endsWith(QLatin1String("/Contents/MacOS")))
        return QDir::cleanPath(exeDir + QLatin1String("/../PlugIns/quarry"));
#endif
    return exeDir + QLatin1String("/plugins/quarry");
}

} // namespace quarry
