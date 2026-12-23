#include "import_controller.h"

#include "connection_form_model.h"
#include "connection_list_model.h"

#include <quarry/connection_store.h>
#include <quarry/ssh_tunnel_config.h>

#include <utility>

namespace quarry::ui {

namespace {

std::optional<SecretKind> sshKindOf(const ConnectionProfile &profile)
{
    const SshTunnelConfig tunnel = SshTunnelConfig::fromValues(profile.values);
    if (!tunnel.enabled || tunnel.auth == SshAuth::Agent)
        return std::nullopt;
    return tunnel.auth == SshAuth::Key ? SecretKind::SshPassphrase : SecretKind::SshPassword;
}

QString engineName(const ImportedConnection &connection)
{
    const QString &id = connection.profile.providerId;
    if (id == QLatin1String("postgres"))
        return QStringLiteral("PostgreSQL");
    if (id == QLatin1String("mysql"))
        return QStringLiteral("MySQL / MariaDB");
    if (id == QLatin1String("mssql"))
        return QStringLiteral("SQL Server");
    if (id == QLatin1String("sqlite"))
        return QStringLiteral("SQLite");
    return connection.sourceDriver;
}

} // namespace

ImportController::ImportController(QObject *parent)
    : QObject(parent)
    , m_credentials(this)
{
    m_pool.setMaxThreadCount(1);
    m_write = [this](QUuid id, SecretKind kind, QString value) {
        m_credentials.writeSecret(id, kind, std::move(value));
    };
    connect(&m_credentials, &CredentialStore::secretWritten, this,
            &ImportController::secretWritten);
    connect(&m_credentials, &CredentialStore::secretFailed, this,
            [this](QUuid id, SecretKind kind, const Error &) { secretRefused(id, kind); });
}

void ImportController::setConnections(ConnectionController *connections)
{
    if (connections == m_connections)
        return;
    m_connections = connections;
    emit connectionsChanged();
}

QString ImportController::defaultPath()
{
    return defaultDBeaverDataSourcesPath();
}

void ImportController::load(const QString &path)
{
    if (m_busy)
        return;
    setBusy(true);
    m_pool.start([this, path] {
        auto result = readDBeaverConnections(path);
        QMetaObject::invokeMethod(
            this, [this, result = std::move(result)]() mutable { onLoaded(std::move(result)); },
            Qt::QueuedConnection);
    });
}

void ImportController::onLoaded(Result<DBeaverImport> &&result)
{
    m_found.clear();
    m_rows.clear();
    m_error.clear();
    m_passwordsUnreadable = false;
    if (result) {
        m_found = result->connections;
        m_passwordsUnreadable = result->passwordsUnreadable;
        for (const ImportedConnection &c : std::as_const(m_found)) {
            const bool supported = !c.profile.providerId.isEmpty();
            m_rows.append(QVariantMap {
                { QStringLiteral("name"), c.profile.name },
                { QStringLiteral("engine"), engineName(c) },
                { QStringLiteral("summary"),
                  supported ? ConnectionListModel::summaryOf(c.profile) : QString() },
                { QStringLiteral("production"), c.profile.production },
                { QStringLiteral("supported"), supported },
                { QStringLiteral("exists"), supported && exists(c.profile) },
                { QStringLiteral("hasPassword"), !c.password.isEmpty() },
            });
        }
    } else {
        m_error = result.error().message;
    }
    setBusy(false);
    emit rowsChanged();
}

bool ImportController::exists(const ConnectionProfile &profile) const
{
    if (m_connections == nullptr)
        return false;
    const ConnectionListModel *model = m_connections->model();
    for (int row = 0; row < model->rowCount(); ++row) {
        const QModelIndex index = model->index(row);
        if (model->data(index, ConnectionListModel::ProviderIdRole).toString() == profile.providerId
            && model->data(index, ConnectionListModel::NameRole)
                    .toString()
                    .compare(profile.name, Qt::CaseInsensitive)
                == 0) {
            return true;
        }
    }
    return false;
}

void ImportController::importRows(const QVariantList &indexes)
{
    if (m_busy || m_connections == nullptr)
        return;
    m_queue.clear();
    for (const QVariant &value : indexes) {
        const int i = value.toInt();
        if (i >= 0 && i < m_found.size() && !m_found[i].profile.providerId.isEmpty())
            m_queue.append(m_found[i]);
    }
    if (m_queue.isEmpty())
        return;
    m_imported = 0;
    m_askLater = 0;
    setBusy(true);
    next();
}

void ImportController::next()
{
    if (m_queue.isEmpty()) {
        m_current = {};
        setBusy(false);
        emit imported(m_imported, m_askLater);
        return;
    }
    m_current = m_queue.takeFirst();
    m_lost = false;
    ConnectionProfile &profile = m_current.profile;
    profile.id = QUuid::createUuid(); // known now: the secrets are written under it first
    const bool noPassword = profile.providerId == QLatin1String("sqlite")
        || profile.values.value(QStringLiteral("authentication")).toString()
            == QLatin1String("windows");
    profile.passwordMode = noPassword  ? PasswordMode::None
        : m_current.password.isEmpty() ? PasswordMode::AskEveryTime
                                       : PasswordMode::Saved;
    if (sshKindOf(profile) == SecretKind::SshPassword && m_current.sshSecret.isEmpty())
        profile.values.insert(QLatin1String(kSshSecretModeKey), QStringLiteral("ask"));
    writeNext();
}

// The keychain first, one secret at a time; then the store.
void ImportController::writeNext()
{
    ConnectionProfile &profile = m_current.profile;
    if (!m_current.password.isEmpty() && profile.passwordMode == PasswordMode::Saved) {
        m_waiting = true;
        m_waitingKind = SecretKind::Password;
        m_write(profile.id, m_waitingKind, std::exchange(m_current.password, QString()));
        return;
    }
    if (const auto kind = sshKindOf(profile); kind && !m_current.sshSecret.isEmpty()) {
        m_waiting = true;
        m_waitingKind = *kind;
        m_write(profile.id, m_waitingKind, std::exchange(m_current.sshSecret, QString()));
        return;
    }
    m_connections->model()->store()->save(profile, {});
    ++m_imported;
    if (m_lost)
        ++m_askLater;
    // Queued: a long list does not recurse, and the UI breathes between connections.
    QMetaObject::invokeMethod(this, &ImportController::next, Qt::QueuedConnection);
}

void ImportController::secretWritten(QUuid id, SecretKind kind)
{
    if (!m_waiting || m_current.profile.id != id || kind != m_waitingKind)
        return;
    m_waiting = false;
    writeNext();
}

void ImportController::secretRefused(QUuid id, SecretKind kind)
{
    if (!m_waiting || m_current.profile.id != id || kind != m_waitingKind)
        return;
    m_waiting = false;
    m_lost = true;
    if (kind == SecretKind::Password)
        m_current.profile.passwordMode = PasswordMode::AskEveryTime;
    else
        m_current.profile.values.insert(QLatin1String(kSshSecretModeKey), QStringLiteral("ask"));
    writeNext();
}

void ImportController::setBusy(bool busy)
{
    if (busy == m_busy)
        return;
    m_busy = busy;
    emit busyChanged();
}

} // namespace quarry::ui
