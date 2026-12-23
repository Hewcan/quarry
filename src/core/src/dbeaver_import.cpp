#include <quarry/dbeaver_import.h>
#include <quarry/ssh_tunnel_config.h>

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>

#include <algorithm>
#include <array>
#include <memory>
#include <openssl/evp.h>
#include <optional>

namespace quarry {

namespace {

// Far above any real workspace; keeps a wrong file from filling the memory.
constexpr qint64 kMaxFileBytes = qint64 { 16 } * 1024 * 1024;
constexpr int kAesBlock = 16;

// DBeaver encrypts credentials-config.json with this key, the same in every installation and
// published in its source: it hides the passwords from a casual look, nothing more.
constexpr std::array<unsigned char, kAesBlock> kDBeaverKey
    = { 0xba, 0xbb, 0x4a, 0x9f, 0x77, 0x4a, 0xb8, 0x53,
        0xc9, 0x6c, 0x2d, 0x65, 0x3d, 0xfe, 0x54, 0x4a };

QString tr(const char *text)
{
    return QCoreApplication::translate("quarry::DBeaverImport", text);
}

std::optional<QByteArray> readFile(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > kMaxFileBytes)
        return std::nullopt;
    return file.readAll();
}

// AES-128-CBC with PKCS#7 padding; the first block of the file is the IV.
std::optional<QByteArray> decrypt(const QByteArray &data)
{
    if (data.size() < qsizetype { 2 } * kAesBlock || data.size() % kAesBlock != 0)
        return std::nullopt;
    const std::unique_ptr<EVP_CIPHER_CTX, decltype(&EVP_CIPHER_CTX_free)> context(
        EVP_CIPHER_CTX_new(), &EVP_CIPHER_CTX_free);
    const auto *bytes = reinterpret_cast<const unsigned char *>(data.constData());
    if (!context
        || EVP_DecryptInit_ex(context.get(), EVP_aes_128_cbc(), nullptr, kDBeaverKey.data(), bytes)
            != 1) {
        return std::nullopt;
    }
    QByteArray plain(data.size(), '\0');
    auto *out = reinterpret_cast<unsigned char *>(plain.data());
    int length = 0;
    int rest = 0;
    if (EVP_DecryptUpdate(context.get(), out, &length, bytes + kAesBlock,
                          static_cast<int>(data.size()) - kAesBlock)
            != 1
        || EVP_DecryptFinal_ex(context.get(), out + length, &rest) != 1) {
        return std::nullopt;
    }
    plain.truncate(length + rest);
    return plain;
}

// Ports are strings in some versions and numbers in others.
int portOf(const QJsonValue &value, int fallback)
{
    bool ok = false;
    const int port = value.toVariant().toString().toInt(&ok);
    return ok && port > 0 && port <= 65535 ? port : fallback;
}

QString providerFor(const QString &provider, const QString &driver)
{
    const QString both = (provider + u'/' + driver).toLower();
    // Redshift, Cockroach and friends speak the protocol but are their own DBeaver providers.
    if (provider == QLatin1String("postgresql"))
        return QStringLiteral("postgres");
    if (provider == QLatin1String("mysql") || provider == QLatin1String("mariadb"))
        return QStringLiteral("mysql");
    if (provider == QLatin1String("sqlserver") || provider == QLatin1String("mssql"))
        return QStringLiteral("mssql");
    if (both.contains(QLatin1String("sqlite")))
        return QStringLiteral("sqlite");
    return {};
}

void readTunnel(const QJsonObject &handler, const QJsonObject &secrets, ImportedConnection &out)
{
    if (!handler.value(u"enabled").toBool())
        return;
    const QJsonObject properties = handler.value(u"properties").toObject();
    SshTunnelConfig tunnel;
    tunnel.enabled = true;
    tunnel.host = properties.value(u"host").toString();
    tunnel.port = portOf(properties.value(u"port"), tunnel.port);
    tunnel.user = secrets.value(u"user").toString();
    if (tunnel.user.isEmpty())
        tunnel.user = handler.value(u"user").toString(properties.value(u"user").toString());
    const QString auth = properties.value(u"authType").toString();
    if (auth == QLatin1String("PUBLIC_KEY")) {
        tunnel.auth = SshAuth::Key;
        tunnel.keyPath = properties.value(u"keyPath").toString();
    } else if (auth == QLatin1String("AGENT")) {
        tunnel.auth = SshAuth::Agent;
    }
    tunnel.toValues(out.profile.values);
    if (tunnel.auth != SshAuth::Agent)
        out.sshSecret = secrets.value(u"password").toString();
}

ImportedConnection translate(const QJsonObject &source, const QJsonObject &secrets)
{
    ImportedConnection out;
    const QString provider = source.value(u"provider").toString();
    const QString driver = source.value(u"driver").toString();
    const QJsonObject configuration = source.value(u"configuration").toObject();
    const QJsonObject login = secrets.value(u"#connection").toObject();

    out.sourceDriver = provider + u'/' + driver;
    out.profile.name = source.value(u"name").toString().trimmed();
    out.profile.providerId = providerFor(provider, driver);
    out.profile.production = configuration.value(u"type").toString() == QLatin1String("prod");
    const QString &engine = out.profile.providerId;
    if (engine.isEmpty())
        return out;

    QVariantMap &values = out.profile.values;
    const QString database = configuration.value(u"database").toString();
    if (engine == QLatin1String("sqlite")) {
        values.insert(QStringLiteral("file"), database);
        return out;
    }

    const QString host = configuration.value(u"host").toString();
    QString user = login.value(u"user").toString();
    if (user.isEmpty())
        user = configuration.value(u"user").toString();
    values.insert(QStringLiteral("user"), user);
    out.password = login.value(u"password").toString();

    if (engine == QLatin1String("mssql")) {
        values.insert(QStringLiteral("server"), host);
        values.insert(QStringLiteral("port"), portOf(configuration.value(u"port"), 1433));
        values.insert(QStringLiteral("database"), database);
        const bool windows = configuration.value(u"auth-model")
                                 .toString()
                                 .contains(QLatin1String("windows"), Qt::CaseInsensitive);
        values.insert(QStringLiteral("authentication"),
                      windows ? QStringLiteral("windows") : QStringLiteral("sql"));
        if (windows)
            out.password.clear();
    } else {
        const bool postgres = engine == QLatin1String("postgres");
        values.insert(QStringLiteral("host"), host);
        values.insert(QStringLiteral("port"),
                      portOf(configuration.value(u"port"), postgres ? 5432 : 3306));
        // Required by the PostgreSQL form; its servers always have this one.
        values.insert(QStringLiteral("database"),
                      postgres && database.isEmpty() ? QStringLiteral("postgres") : database);
    }

    readTunnel(configuration.value(u"handlers").toObject().value(u"ssh_tunnel").toObject(),
               secrets.value(u"network/ssh_tunnel").toObject(), out);
    return out;
}

} // namespace

Result<DBeaverImport> readDBeaverConnections(const QString &dataSourcesPath)
{
    const auto data = readFile(dataSourcesPath);
    if (!data) {
        return fail({ ErrorKind::NotFound,
                      tr("The DBeaver connections file could not be read."),
                      dataSourcesPath,
                      {},
                      {} });
    }
    QJsonParseError parse;
    const QJsonDocument document = QJsonDocument::fromJson(*data, &parse);
    const QJsonValue sources = document.object().value(u"connections");
    if (!sources.isObject()) {
        return fail({ ErrorKind::Unsupported,
                      tr("This is not a DBeaver connections file."),
                      parse.errorString(),
                      {},
                      {} });
    }

    DBeaverImport result;
    QJsonObject credentials;
    const QString secretsPath
        = QFileInfo(dataSourcesPath).dir().filePath(QStringLiteral("credentials-config.json"));
    if (QFileInfo::exists(secretsPath)) {
        std::optional<QByteArray> plain;
        if (const auto encrypted = readFile(secretsPath))
            plain = decrypt(*encrypted);
        if (plain) {
            credentials = QJsonDocument::fromJson(*plain).object();
            plain->fill('\0');
        }
        result.passwordsUnreadable = credentials.isEmpty();
    }

    const QJsonObject connections = sources.toObject();
    for (auto it = connections.begin(); it != connections.end(); ++it) {
        ImportedConnection connection
            = translate(it.value().toObject(), credentials.value(it.key()).toObject());
        if (!connection.profile.name.isEmpty())
            result.connections.append(std::move(connection));
    }
    std::stable_sort(result.connections.begin(), result.connections.end(),
                     [](const ImportedConnection &a, const ImportedConnection &b) {
                         return a.profile.name.localeAwareCompare(b.profile.name) < 0;
                     });
    return result;
}

QString defaultDBeaverDataSourcesPath()
{
#if defined(Q_OS_WIN)
    const QString base = qEnvironmentVariable("APPDATA") + QStringLiteral("/DBeaverData");
#elif defined(Q_OS_MACOS)
    const QString base = QDir::homePath() + QStringLiteral("/Library/DBeaverData");
#else
    const QString base = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)
        + QStringLiteral("/DBeaverData");
#endif
    return QDir::cleanPath(base + QStringLiteral("/workspace6/General/.dbeaver/data-sources.json"));
}

} // namespace quarry
