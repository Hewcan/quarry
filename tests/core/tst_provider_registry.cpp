#include "tcp_test_server.h"

#include <quarry/provider_registry.h>
#include <quarry/ssh_host_key.h>
#include <quarry/ssh_tunnel_config.h>

#include <QDir>
#include <QFile>
#include <QLibrary>
#include <QTemporaryDir>
#include <QtTest>

using namespace quarry;

class TstProviderRegistry : public QObject
{
    Q_OBJECT

private slots:
    void scanListsWithoutLoading();
    void providerLoadsLazilyAndCaches();
    void loadAsyncLoadsOffTheCallingThread();
    void loadAsyncReportsAnUnknownEngine();
    void loadAsyncDropsTheAnswerOfADeadContext();
    void incompatibleApiIsRejected();
    void unknownIdFails();
    void missingDirectoryIsEmpty();
    void onlyOfficialDriversAreConsidered();
    void officialDriversLoadFromTheFixedFolder();
    void mixedFolderKeepsOnlyTheOfficialDriver();
    void symlinksAreIgnored();
    void aFailingEngineDoesNotAffectTheOthers();
    void knownHostsDefaultsAndSetter();
    void sshOnEngineWithoutCapabilityIsUnsupported();
    void sshWithIncompleteSettingsFails();
    void sshWrapsTheConnectionAndOpensTheTunnelFirst();
};

void TstProviderRegistry::scanListsWithoutLoading()
{
    ProviderRegistry registry;
    registry.setAllowedDrivers({ QStringLiteral("dummy"), QStringLiteral("dummy_future") });
    registry.scan(QStringLiteral(QUARRY_TEST_PLUGIN_DIR));

    QCOMPARE(registry.available().size(), size_t(1));
    QCOMPARE(registry.available().front().id, QStringLiteral("dummy"));
    QCOMPARE(registry.available().front().displayName, QStringLiteral("Dummy"));
    QCOMPARE(registry.available().front().version, QVersionNumber(0, 1, 0));
    QVERIFY(!registry.isLoaded(QStringLiteral("dummy")));
}

void TstProviderRegistry::providerLoadsLazilyAndCaches()
{
    ProviderRegistry registry;
    registry.setAllowedDrivers({ QStringLiteral("dummy"), QStringLiteral("dummy_future") });
    registry.scan(QStringLiteral(QUARRY_TEST_PLUGIN_DIR));

    QString error;
    IDatabaseProvider *p = registry.provider(QStringLiteral("dummy"), &error);
    QVERIFY2(p, qPrintable(error));
    QCOMPARE(p->info().id, QStringLiteral("dummy"));
    QVERIFY(registry.isLoaded(QStringLiteral("dummy")));
    QCOMPARE(registry.provider(QStringLiteral("dummy")), p);
}

void TstProviderRegistry::loadAsyncLoadsOffTheCallingThread()
{
    ProviderRegistry registry;
    registry.setAllowedDrivers({ QStringLiteral("dummy"), QStringLiteral("dummy_future") });
    registry.scan(QStringLiteral(QUARRY_TEST_PLUGIN_DIR));
    const QString id = QStringLiteral("dummy");
    QVERIFY(registry.loadedProvider(id) == nullptr);

    QObject context;
    bool called = false;
    IDatabaseProvider *got = nullptr;
    QThread *callbackThread = nullptr;
    registry.loadAsync(id, &context, [&](IDatabaseProvider *p, const QString &) {
        called = true;
        got = p;
        callbackThread = QThread::currentThread();
    });
    QVERIFY(!called); // the answer comes from the event loop, not inside the call
    QTRY_VERIFY_WITH_TIMEOUT(called, 10000);
    QVERIFY(got != nullptr);
    QCOMPARE(callbackThread, QThread::currentThread());
    QCOMPARE(registry.loadedProvider(id), got);
    QCOMPARE(registry.provider(id), got); // the same cached instance

    // Already loaded: answered at once.
    bool again = false;
    registry.loadAsync(id, &context,
                       [&](IDatabaseProvider *p, const QString &) { again = p == got; });
    QVERIFY(again);
}

void TstProviderRegistry::loadAsyncReportsAnUnknownEngine()
{
    ProviderRegistry registry;
    registry.setAllowedDrivers({ QStringLiteral("dummy"), QStringLiteral("dummy_future") });
    registry.scan(QStringLiteral(QUARRY_TEST_PLUGIN_DIR));
    QObject context;
    bool called = false;
    QString message;
    IDatabaseProvider *got = reinterpret_cast<IDatabaseProvider *>(1);
    registry.loadAsync(QStringLiteral("nope"), &context,
                       [&](IDatabaseProvider *p, const QString &m) {
                           called = true;
                           got = p;
                           message = m;
                       });
    QTRY_VERIFY_WITH_TIMEOUT(called, 10000);
    QVERIFY(got == nullptr);
    QVERIFY(!message.isEmpty());
}

void TstProviderRegistry::loadAsyncDropsTheAnswerOfADeadContext()
{
    ProviderRegistry registry;
    registry.setAllowedDrivers({ QStringLiteral("dummy"), QStringLiteral("dummy_future") });
    registry.scan(QStringLiteral(QUARRY_TEST_PLUGIN_DIR));
    bool called = false;
    {
        QObject context;
        registry.loadAsync(QStringLiteral("dummy"), &context,
                           [&](IDatabaseProvider *, const QString &) { called = true; });
    }
    // The registry waits for the pending load in its destructor; the library ends up loaded.
    QTRY_VERIFY_WITH_TIMEOUT(registry.loadedProvider(QStringLiteral("dummy")) != nullptr, 10000);
    QTest::qWait(20);
    QVERIFY(!called);
}

void TstProviderRegistry::incompatibleApiIsRejected()
{
    ProviderRegistry registry;
    registry.setAllowedDrivers({ QStringLiteral("dummy"), QStringLiteral("dummy_future") });
    registry.scan(QStringLiteral(QUARRY_TEST_PLUGIN_DIR));

    QCOMPARE(registry.rejected().size(), size_t(1));
    QVERIFY(registry.rejected().front().reason.contains(QStringLiteral("API version"),
                                                        Qt::CaseInsensitive));

    QString error;
    QVERIFY(registry.provider(QStringLiteral("future"), &error) == nullptr);
    QVERIFY(!error.isEmpty());
}

void TstProviderRegistry::unknownIdFails()
{
    ProviderRegistry registry;
    registry.setAllowedDrivers({ QStringLiteral("dummy"), QStringLiteral("dummy_future") });
    registry.scan(QStringLiteral(QUARRY_TEST_PLUGIN_DIR));

    QString error;
    QVERIFY(registry.provider(QStringLiteral("nope"), &error) == nullptr);
    QVERIFY(!error.isEmpty());
}

void TstProviderRegistry::missingDirectoryIsEmpty()
{
    ProviderRegistry registry;
    registry.scan(QStringLiteral(QUARRY_TEST_PLUGIN_DIR "/does-not-exist"));
    QVERIFY(registry.available().empty());
    QVERIFY(registry.rejected().empty());
}

void TstProviderRegistry::onlyOfficialDriversAreConsidered()
{
    // The default list does not include the test plugins: they are ignored, not even rejected.
    ProviderRegistry registry;
    registry.scan(QStringLiteral(QUARRY_TEST_PLUGIN_DIR));
    QVERIFY(registry.available().empty());
    QVERIFY(registry.rejected().empty());
    QString error;
    QVERIFY(registry.provider(QStringLiteral("dummy"), &error) == nullptr);
    QVERIFY(!error.isEmpty());
}

void TstProviderRegistry::officialDriversLoadFromTheFixedFolder()
{
    ProviderRegistry registry;
    registry.scan(QStringLiteral(QUARRY_PLUGIN_DIR));
    QVERIFY(registry.rejected().empty());
    QVERIFY(!registry.available().empty());
    for (const ProviderEntry &entry : registry.available()) {
        QVERIFY(ProviderRegistry::officialDrivers().contains(entry.id));
        QCOMPARE(entry.apiVersion, kProviderApiVersion);
        QVERIFY(!registry.isLoaded(entry.id)); // loaded only when a connection needs it
    }
    QString error;
    QVERIFY2(registry.provider(QStringLiteral("sqlite"), &error), qPrintable(error));
    for (const ProviderEntry &entry : registry.available())
        QCOMPARE(registry.isLoaded(entry.id), entry.id == QStringLiteral("sqlite"));
}

namespace {

// Copies the first library in `fromDir` whose name starts with `stem` to `toDir/newName`.
bool copyLibrary(const QString &fromDir, const QString &stem, const QString &toDir,
                 const QString &newName)
{
    const QFileInfoList files = QDir(fromDir).entryInfoList(QDir::Files);
    for (const QFileInfo &f : files) {
        if (f.fileName().startsWith(stem) && QLibrary::isLibrary(f.absoluteFilePath()))
            return QFile::copy(f.absoluteFilePath(),
                               toDir + QLatin1Char('/') + newName + QLatin1Char('.')
                                   + f.suffix());
    }
    return false;
}

} // namespace

void TstProviderRegistry::mixedFolderKeepsOnlyTheOfficialDriver()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString plugins = QStringLiteral(QUARRY_PLUGIN_DIR);
    const QString tests = QStringLiteral(QUARRY_TEST_PLUGIN_DIR);
    QVERIFY(copyLibrary(plugins, QStringLiteral("quarry_provider_sqlite"), dir.path(),
                        QStringLiteral("quarry_provider_sqlite")));
    // A third-party library, and one that wears an official file name but declares another id.
    QVERIFY(copyLibrary(tests, QStringLiteral("quarry_provider_dummy."), dir.path(),
                        QStringLiteral("thirdparty")));
    QVERIFY(copyLibrary(tests, QStringLiteral("quarry_provider_dummy."), dir.path(),
                        QStringLiteral("quarry_provider_postgres")));

    ProviderRegistry registry;
    registry.scan(dir.path());
    QCOMPARE(registry.available().size(), size_t(1));
    QCOMPARE(registry.available().front().id, QStringLiteral("sqlite"));
    QCOMPARE(registry.rejected().size(), size_t(1)); // the impostor; the third party is ignored
    QVERIFY(registry.rejected().front().reason.contains(QStringLiteral("file name")));

    QString error;
    QVERIFY(registry.provider(QStringLiteral("postgres"), &error) == nullptr);
    QVERIFY(registry.provider(QStringLiteral("dummy"), &error) == nullptr);
    QVERIFY2(registry.provider(QStringLiteral("sqlite"), &error), qPrintable(error));
}

void TstProviderRegistry::symlinksAreIgnored()
{
#ifdef Q_OS_UNIX
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QVERIFY(copyLibrary(QStringLiteral(QUARRY_PLUGIN_DIR), QStringLiteral("quarry_provider_sqlite"),
                        dir.path(), QStringLiteral("real_sqlite")));
    const QFileInfoList real = QDir(dir.path()).entryInfoList(QDir::Files);
    QCOMPARE(real.size(), 1);
    QVERIFY(QFile::link(real.front().absoluteFilePath(),
                        dir.filePath(QStringLiteral("quarry_provider_sqlite.") +
                                     real.front().suffix())));
    ProviderRegistry registry;
    registry.scan(dir.path());
    QVERIFY(registry.available().empty());
    QVERIFY(registry.rejected().empty());
#else
    QSKIP("Real symbolic links need Unix.");
#endif
}

void TstProviderRegistry::aFailingEngineDoesNotAffectTheOthers()
{
    ProviderRegistry registry;
    registry.setAllowedDrivers({ QStringLiteral("dummy"), QStringLiteral("dummy_future") });
    registry.scan(QStringLiteral(QUARRY_TEST_PLUGIN_DIR));
    QString error;
    QVERIFY(registry.provider(QStringLiteral("future"), &error) == nullptr);
    QVERIFY(!error.isEmpty());
    QVERIFY2(registry.provider(QStringLiteral("dummy"), &error), qPrintable(error));

    ConnectionProfile profile;
    profile.providerId = QStringLiteral("future");
    const auto failed = registry.createConnection(profile, {});
    QVERIFY(!failed.has_value());
    QCOMPARE(failed.error().kind, ErrorKind::NotFound);
    QVERIFY(registry.isLoaded(QStringLiteral("dummy")));
}

namespace {

ConnectionProfile sshProfile(const QString &providerId, int sshPort)
{
    ConnectionProfile profile;
    profile.id = QUuid::createUuid();
    profile.providerId = providerId;
    SshTunnelConfig tunnel;
    tunnel.enabled = true;
    tunnel.host = QStringLiteral("127.0.0.1");
    tunnel.port = sshPort;
    tunnel.user = QStringLiteral("nobody");
    tunnel.toValues(profile.values);
    return profile;
}

} // namespace

void TstProviderRegistry::knownHostsDefaultsAndSetter()
{
    ProviderRegistry registry;
    const std::shared_ptr<KnownHostsStore> lazy = registry.knownHosts();
    QVERIFY(lazy);
    QCOMPARE(registry.knownHosts(), lazy); // created once

    const auto custom = std::make_shared<KnownHostsStore>(QStringLiteral("unused"));
    registry.setKnownHosts(custom);
    QCOMPARE(registry.knownHosts(), custom);
}

void TstProviderRegistry::sshOnEngineWithoutCapabilityIsUnsupported()
{
    ProviderRegistry registry;
    registry.scan(QStringLiteral(QUARRY_PLUGIN_DIR));
    const auto result = registry.createConnection(sshProfile(QStringLiteral("sqlite"), 22), {});
    QVERIFY(!result.has_value());
    QCOMPARE(result.error().kind, ErrorKind::Unsupported);
    QVERIFY(!result.error().message.isEmpty());
}

void TstProviderRegistry::sshWithIncompleteSettingsFails()
{
    ProviderRegistry registry;
    registry.scan(QStringLiteral(QUARRY_PLUGIN_DIR));
    ConnectionProfile profile = sshProfile(QStringLiteral("postgres"), 22);
    profile.values.insert(QStringLiteral("ssh.host"), QString());
    const auto result = registry.createConnection(profile, {});
    QVERIFY(!result.has_value());
    QCOMPARE(result.error().kind, ErrorKind::Connection);
}

void TstProviderRegistry::sshWrapsTheConnectionAndOpensTheTunnelFirst()
{
    QTemporaryDir dir;
    ProviderRegistry registry;
    registry.scan(QStringLiteral(QUARRY_PLUGIN_DIR));
    registry.setKnownHosts(
        std::make_shared<KnownHostsStore>(dir.filePath(QStringLiteral("known_hosts"))));

    ConnectionProfile profile = sshProfile(QStringLiteral("postgres"), quarry::test::unusedPort());
    profile.values.insert(QStringLiteral("database"), QStringLiteral("db"));
    profile.values.insert(QStringLiteral("user"), QStringLiteral("u"));
    auto result = registry.createConnection(profile, {});
    QVERIFY2(result.has_value(), result.has_value() ? "" : qPrintable(result.error().message));
    std::unique_ptr<IConnection> connection = std::move(result).value();
    QVERIFY(!connection->isOpen());

    // Nothing listens on the SSH port: only the decorator can fail like this, because the plain
    // PostgreSQL connection never looks at the ssh.* settings.
    const auto opened = connection->open(CancellationToken());
    QVERIFY(!opened.has_value());
    QCOMPARE(opened.error().kind, ErrorKind::Connection);
    QVERIFY2(opened.error().message.contains(QLatin1String("SSH")),
             qPrintable(opened.error().message));
    QVERIFY(!connection->isOpen());
    connection->close(); // idempotent
    connection->requestCancel(); // idle: must not crash
}

QTEST_GUILESS_MAIN(TstProviderRegistry)
#include "tst_provider_registry.moc"
