#include <quarry/dbeaver_import.h>
#include <quarry/ssh_tunnel_config.h>

#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

#include <algorithm>
#include <array>
#include <openssl/evp.h>

using namespace quarry;

namespace {

const char *const kSources = R"({
  "folders": {},
  "connections": {
    "pg": { "provider": "postgresql", "driver": "postgres-jdbc", "name": "Shop",
            "configuration": { "host": "db.example.test", "port": "5433", "database": "",
                               "type": "prod", "handlers": { "ssh_tunnel": {
              "enabled": true, "properties": { "host": "jump.example.test", "port": 2222,
                                               "authType": "PUBLIC_KEY",
                                               "keyPath": "/keys/id" } } } } },
    "my": { "provider": "mysql", "driver": "mariaDB", "name": "Blog",
            "configuration": { "host": "localhost", "database": "blog", "user": "old-style" } },
    "lite": { "provider": "generic", "driver": "sqlite_jdbc", "name": "Notes",
              "configuration": { "database": "/data/notes.db" } },
    "ms": { "provider": "sqlserver", "driver": "microsoft", "name": "Payroll",
            "configuration": { "host": "win", "auth-model": "sqlserver_windows" } },
    "ora": { "provider": "oracle", "driver": "oracle_thin", "name": "Legacy",
             "configuration": {} }
  }
})";

const char *const kCredentials = R"({
  "pg": { "#connection": { "user": "app", "password": "made-up-pw" },
          "network/ssh_tunnel": { "user": "tunnel", "password": "made-up-phrase" } }
})";

// As DBeaver writes it: AES-128-CBC with its published key, the IV first.
QByteArray encrypt(const QByteArray &plain)
{
    constexpr std::array<unsigned char, 16> key
        = { 0xba, 0xbb, 0x4a, 0x9f, 0x77, 0x4a, 0xb8, 0x53,
            0xc9, 0x6c, 0x2d, 0x65, 0x3d, 0xfe, 0x54, 0x4a };
    constexpr std::array<unsigned char, 16> iv = {};
    QByteArray out(plain.size() + 16, '\0');
    auto *bytes = reinterpret_cast<unsigned char *>(out.data());
    int length = 0;
    int rest = 0;
    EVP_CIPHER_CTX *context = EVP_CIPHER_CTX_new();
    EVP_EncryptInit_ex(context, EVP_aes_128_cbc(), nullptr, key.data(), iv.data());
    EVP_EncryptUpdate(context, bytes, &length,
                      reinterpret_cast<const unsigned char *>(plain.constData()),
                      static_cast<int>(plain.size()));
    EVP_EncryptFinal_ex(context, bytes + length, &rest);
    EVP_CIPHER_CTX_free(context);
    out.truncate(length + rest);
    return QByteArray(16, '\0') + out;
}

void write(const QString &path, const QByteArray &data)
{
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(data);
}

ImportedConnection named(const DBeaverImport &import, const QString &name)
{
    const auto it = std::ranges::find_if(
        import.connections, [&](const ImportedConnection &c) { return c.profile.name == name; });
    return it == import.connections.end() ? ImportedConnection() : *it;
}

} // namespace

class TstDbeaverImport : public QObject
{
    Q_OBJECT

private slots:
    void translatesEveryEngineAndItsSecrets()
    {
        QTemporaryDir dir;
        write(dir.filePath(QStringLiteral("data-sources.json")), kSources);
        write(dir.filePath(QStringLiteral("credentials-config.json")), encrypt(kCredentials));

        const auto result
            = readDBeaverConnections(dir.filePath(QStringLiteral("data-sources.json")));
        QVERIFY(result);
        QCOMPARE(result->connections.size(), 5);
        QVERIFY(!result->passwordsUnreadable);

        const ImportedConnection pg = named(*result, QStringLiteral("Shop"));
        QCOMPARE(pg.profile.providerId, QStringLiteral("postgres"));
        QVERIFY(pg.profile.production);
        QCOMPARE(pg.profile.values.value(QStringLiteral("port")).toInt(), 5433);
        QCOMPARE(pg.profile.values.value(QStringLiteral("database")).toString(),
                 QStringLiteral("postgres"));
        QCOMPARE(pg.profile.values.value(QStringLiteral("user")).toString(), QStringLiteral("app"));
        QCOMPARE(pg.password, QStringLiteral("made-up-pw"));
        QCOMPARE(pg.sshSecret, QStringLiteral("made-up-phrase"));
        const SshTunnelConfig tunnel = SshTunnelConfig::fromValues(pg.profile.values);
        QVERIFY(tunnel.enabled);
        QCOMPARE(tunnel.host, QStringLiteral("jump.example.test"));
        QCOMPARE(tunnel.port, 2222);
        QCOMPARE(tunnel.user, QStringLiteral("tunnel"));
        QVERIFY(tunnel.auth == SshAuth::Key);
        // No secret ever travels inside the values: the store keeps those on disk.
        for (const QVariant &value : pg.profile.values)
            QVERIFY(!value.toString().startsWith(QStringLiteral("made-up")));

        const ImportedConnection my = named(*result, QStringLiteral("Blog"));
        QCOMPARE(my.profile.providerId, QStringLiteral("mysql"));
        QCOMPARE(my.profile.values.value(QStringLiteral("port")).toInt(), 3306);
        QCOMPARE(my.profile.values.value(QStringLiteral("user")).toString(),
                 QStringLiteral("old-style"));

        const ImportedConnection lite = named(*result, QStringLiteral("Notes"));
        QCOMPARE(lite.profile.providerId, QStringLiteral("sqlite"));
        QCOMPARE(lite.profile.values.value(QStringLiteral("file")).toString(),
                 QStringLiteral("/data/notes.db"));

        const ImportedConnection ms = named(*result, QStringLiteral("Payroll"));
        QCOMPARE(ms.profile.providerId, QStringLiteral("mssql"));
        QCOMPARE(ms.profile.values.value(QStringLiteral("authentication")).toString(),
                 QStringLiteral("windows"));

        QVERIFY(named(*result, QStringLiteral("Legacy")).profile.providerId.isEmpty());
    }

    void unreadablePasswordsStillGiveTheConnections()
    {
        QTemporaryDir dir;
        write(dir.filePath(QStringLiteral("data-sources.json")), kSources);
        write(dir.filePath(QStringLiteral("credentials-config.json")), QByteArray(64, 'x'));

        const auto result
            = readDBeaverConnections(dir.filePath(QStringLiteral("data-sources.json")));
        QVERIFY(result);
        QVERIFY(result->passwordsUnreadable);
        QVERIFY(named(*result, QStringLiteral("Shop")).password.isEmpty());
    }

    void refusesWhatIsNotAConnectionsFile()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("other.json"));
        const auto missing = readDBeaverConnections(path);
        QVERIFY(!missing);
        QVERIFY(missing.error().kind == ErrorKind::NotFound);

        write(path, "[1, 2]");
        const auto wrong = readDBeaverConnections(path);
        QVERIFY(!wrong);
        QVERIFY(wrong.error().kind == ErrorKind::Unsupported);
    }
};

QTEST_GUILESS_MAIN(TstDbeaverImport)
#include "tst_dbeaver_import.moc"
