#include "connection_controller.h"

#include "theme_tokens.h"

#include <QDir>
#include <QFileInfo>
#include <QLoggingCategory>

#include <algorithm>
#include <utility>

namespace quarry::ui {

Q_LOGGING_CATEGORY(lcConnections, "quarry.app.connections")

namespace {

constexpr int kPasswordModeMax = static_cast<int>(PasswordMode::AskEveryTime);

QString toId(const QUuid &id)
{
    return id.toString(QUuid::WithoutBraces);
}

QString hintFor(ErrorKind kind)
{
    switch (kind) {
    case ErrorKind::Authentication:
        return ConnectionController::tr("Check the user name and the password.");
    case ErrorKind::Connection:
        return ConnectionController::tr("Check the host, the port and that the server is running.");
    case ErrorKind::Timeout:
        return ConnectionController::tr("The server did not answer in 15 seconds.");
    default:
        return {};
    }
}

QString secretKey(const QUuid &id, SecretKind kind)
{
    return toId(id) + QLatin1Char('/') + QString::number(static_cast<int>(kind));
}

} // namespace

ConnectionController::ConnectionController(QObject *parent)
    : QObject(parent)
    , m_model({}, this)
    , m_form(this)
    , m_core(&m_registry)
    , m_tester(m_registry, this)
    , m_credentials(this)
    , m_preflight(this)
    , m_tree(&m_model, &m_registry, &m_core, this)
{
    m_backend.write
        = [this](QUuid id, QString pw) { m_credentials.writePassword(id, std::move(pw)); };
    m_backend.read = [this](QUuid id) { m_credentials.readPassword(id); };
    m_backend.remove = [this](QUuid id) { m_credentials.deletePassword(id); };
    m_backend.forget = [this](QUuid id) { m_credentials.forgetForSession(id); };
    m_backend.writeSecret = [this](QUuid id, SecretKind kind, QString value) {
        m_credentials.writeSecret(id, kind, std::move(value));
    };
    m_backend.removeSecret
        = [this](QUuid id, SecretKind kind) { m_credentials.deleteSecret(id, kind); };

    m_registry.setKnownHosts(std::make_shared<KnownHostsStore>(KnownHostsStore::defaultPath()));
    m_preflight.useDefaults(m_credentials, m_registry.knownHosts());
    m_tree.setPreflight(&m_preflight);

    SchemaCredentials tree;
    tree.read = [this](QUuid id) { m_backend.read(id); };
    tree.session = [this](QUuid id) { return m_credentials.sessionPassword(id); };
    tree.remember
        = [this](QUuid id, QString pw) { m_credentials.rememberForSession(id, std::move(pw)); };
    tree.forget = [this](QUuid id) { m_backend.forget(id); };
    m_tree.setCredentials(std::move(tree));

    connect(&m_credentials, &CredentialStore::passwordRead, this,
            &ConnectionController::onPasswordRead);
    connect(&m_credentials, &CredentialStore::passwordWritten, this,
            &ConnectionController::onPasswordWritten);
    connect(&m_credentials, &CredentialStore::passwordDeleted, this,
            &ConnectionController::onPasswordDeleted);
    connect(&m_credentials, &CredentialStore::failed, this,
            &ConnectionController::onCredentialFailed);
    // The SSH kinds come through the new family (the old one only carries the database password).
    connect(&m_credentials, &CredentialStore::secretWritten, this,
            &ConnectionController::onSecretWritten);
    connect(&m_credentials, &CredentialStore::secretDeleted, this,
            &ConnectionController::onSecretDeleted);
    connect(&m_credentials, &CredentialStore::secretFailed, this,
            &ConnectionController::onSecretFailed);
    connect(&m_preflight, &ConnectionPreflight::ready, this,
            &ConnectionController::onPreflightReady);
    connect(&m_preflight, &ConnectionPreflight::failed, this,
            &ConnectionController::onPreflightFailed);
    connect(&m_preflight, &ConnectionPreflight::cancelled, this, [this](int request) {
        if (request == m_testPreflight) {
            m_testPreflight = 0;
            setTest(QStringLiteral("idle")); // the user dismissed a prompt: nothing to report
        }
    });

    // A result that arrives after the test was cancelled or reset is stale.
    connect(&m_tester, &ConnectionTester::succeeded, this, [this](const ServerInfo &info) {
        if (m_testState != QLatin1String("testing"))
            return;
        m_preflight.openSucceeded(m_testProfile.id);
        setTest(QStringLiteral("success"),
                tr("Connected to %1 %2").arg(info.product, info.version).trimmed());
    });
    connect(&m_tester, &ConnectionTester::failed, this, [this](const Error &error) {
        if (m_testState != QLatin1String("testing"))
            return;
        const Error shown = m_preflight.openFailed(m_testProfile, error);
        setTest(QStringLiteral("failed"), shown.message, hintForTest(shown), shown.detail);
    });
    connect(&m_tester, &ConnectionTester::cancelled, this,
            [this] { setTest(QStringLiteral("idle")); });
}

void ConnectionController::setDatabasePath(const QString &path)
{
    if (path == m_databasePath)
        return;
    m_databasePath = path;
    m_model.setDatabasePath(path);
    emit configChanged();
}

void ConnectionController::setProviderDirectory(const QString &dir)
{
    if (dir == m_providerDirectory)
        return;
    m_providerDirectory = dir;
    m_scanned = false;
    emit configChanged();
}

void ConnectionController::ensureRegistry()
{
    if (m_scanned)
        return;
    m_scanned = true;
    // shortcut: synchronous metadata scan on the UI thread (no library is loaded); move it to a
    // worker when engines are numerous.
    m_registry.scan(m_providerDirectory.isEmpty() ? ProviderRegistry::defaultPluginDirectory()
                                                  : m_providerDirectory);
    m_model.setRegistry(&m_registry);
    m_engines.clear();
    for (const auto &e : m_registry.available())
        m_engines.append(QVariantMap { { QStringLiteral("id"), e.id },
                                       { QStringLiteral("name"), e.displayName } });
    qCInfo(lcConnections) << "Providers available:" << m_registry.available().size();
    emit enginesChanged();
}

IDatabaseProvider *ConnectionController::providerNow(const QString &providerId)
{
    if (IDatabaseProvider *loaded = m_registry.loadedProvider(providerId))
        return loaded;
    if (m_loadingProviders.contains(providerId))
        return nullptr;
    m_loadingProviders.insert(providerId);
    m_registry.loadAsync(providerId, this,
                         [this, providerId](IDatabaseProvider *found, const QString &) {
                             m_loadingProviders.remove(providerId);
                             if (found != nullptr)
                                 emit providerLoaded(providerId);
                         });
    return nullptr;
}

void ConnectionController::loadProvidersNow()
{
    ensureRegistry();
    for (const auto &entry : m_registry.available())
        m_registry.provider(entry.id);
}

void ConnectionController::connectStore()
{
    if (m_storeConnected)
        return;
    m_storeConnected = true;
    ConnectionStore *s = m_model.store(); // after the model's own connections
    connect(s, &ConnectionStore::saved, this, &ConnectionController::onStoreSaved);
    connect(s, &ConnectionStore::removed, this, &ConnectionController::onStoreRemoved);
    connect(s, &ConnectionStore::failed, this, &ConnectionController::onStoreFailed);
    connect(s, &ConnectionStore::folderSaved, this, &ConnectionController::onFolderSaved);
    connect(s, &ConnectionStore::folderRemoved, this, &ConnectionController::onFolderRemoved);
    connect(s, &ConnectionStore::folderFailed, this, &ConnectionController::onFolderFailed);
}

void ConnectionController::start()
{
    if (m_started)
        return;
    m_started = true;
    ensureRegistry();
    connectStore();
    m_model.start();
    emit startedChanged();
}

// ---- dialog support ----------------------------------------------------------------------------

QVariantMap ConnectionController::draftOf(const ConnectionProfile &p) const
{
    return { { QStringLiteral("id"), p.id.isNull() ? QString() : toId(p.id) },
             { QStringLiteral("providerId"), p.providerId },
             { QStringLiteral("name"), p.name },
             { QStringLiteral("colorIndex"), p.colorIndex },
             { QStringLiteral("production"), p.production },
             { QStringLiteral("recordHistory"), p.recordHistory },
             { QStringLiteral("acceptsDataFiles"), p.acceptsDataFiles },
             { QStringLiteral("folderId"), p.folderId.isNull() ? QString() : toId(p.folderId) },
             { QStringLiteral("passwordMode"), static_cast<int>(p.passwordMode) } };
}

QVariantMap ConnectionController::prepare(const QString &id)
{
    ensureRegistry();
    resetTest();
    if (id.isEmpty()) {
        ConnectionProfile p;
        p.passwordMode = PasswordMode::Saved;
        const auto &all = m_registry.available();
        const bool hasSqlite = std::ranges::any_of(
            all, [](const ProviderEntry &e) { return e.id == QLatin1String("sqlite"); });
        if (hasSqlite)
            p.providerId = QStringLiteral("sqlite");
        else if (!all.empty())
            p.providerId = all.front().id;
        if (!p.providerId.isEmpty())
            selectEngine(p.providerId);
        else
            m_form.setFields({});
        return draftOf(p);
    }
    const auto profile = m_model.profile(QUuid::fromString(id));
    if (!profile) {
        m_form.setFields({});
        return {};
    }
    selectEngineWith(profile->providerId, profile->values);
    return draftOf(*profile);
}

bool ConnectionController::selectEngine(const QString &providerId)
{
    return selectEngineWith(providerId, std::nullopt);
}

bool ConnectionController::selectEngineWith(const QString &providerId,
                                            const std::optional<QVariantMap> &values)
{
    ensureRegistry();
    resetTest();
    auto apply = [this](IDatabaseProvider *provider, const std::optional<QVariantMap> &saved) {
        m_form.setFields(provider->connectionFields(),
                         provider->info().caps.testFlag(Capability::Ssh), provider->info().id);
        if (saved)
            m_form.setValues(*saved);
    };
    if (IDatabaseProvider *loaded = m_registry.loadedProvider(providerId)) {
        m_wantedEngine.clear();
        apply(loaded, values);
        return true;
    }
    // First use of this engine: the plugin loads on a pool thread and the form fills when it is
    // ready (a few ms); another choice in the meantime makes this answer stale.
    m_form.setFields({});
    m_wantedEngine = providerId;
    m_registry.loadAsync(
        providerId, this,
        [this, providerId, values, apply](IDatabaseProvider *provider, const QString &error) {
            if (m_wantedEngine != providerId)
                return;
            m_wantedEngine.clear();
            if (provider == nullptr) {
                setError(tr("The database engine could not be loaded."), error);
                return;
            }
            apply(provider, values);
            emit providerLoaded(providerId);
        });
    return true;
}

ConnectionProfile ConnectionController::profileFrom(const QVariantMap &draft) const
{
    ConnectionProfile p;
    p.id = QUuid::fromString(draft.value(QStringLiteral("id")).toString());
    p.name = draft.value(QStringLiteral("name")).toString().trimmed();
    p.providerId = draft.value(QStringLiteral("providerId")).toString();
    p.values = m_form.values();
    p.colorIndex = draft.value(QStringLiteral("colorIndex"), -1).toInt();
    if (p.colorIndex < -1 || p.colorIndex >= kConnectionColorCount)
        p.colorIndex = -1;
    p.production = draft.value(QStringLiteral("production")).toBool();
    p.recordHistory = draft.value(QStringLiteral("recordHistory"), true).toBool();
    p.acceptsDataFiles = p.providerId == QLatin1String("sqlite")
        && draft.value(QStringLiteral("acceptsDataFiles")).toBool();
    p.folderId = QUuid::fromString(draft.value(QStringLiteral("folderId")).toString());
    // Without a Secret field there is nothing to ask for or to keep.
    const int mode
        = std::clamp(draft.value(QStringLiteral("passwordMode"), 1).toInt(), 0, kPasswordModeMax);
    p.passwordMode = !m_form.hasSecret()               ? PasswordMode::None
        : mode == static_cast<int>(PasswordMode::None) ? PasswordMode::AskEveryTime
                                                       : static_cast<PasswordMode>(mode);
    return p;
}

bool ConnectionController::save(const QVariantMap &draft)
{
    if (m_pending)
        return false;
    ConnectionProfile profile = profileFrom(draft);
    // A new Excel/CSV connection only asks for its name.
    const bool managedFile = profile.acceptsDataFiles && profile.id.isNull()
        && !profile.values.contains(QStringLiteral("file"));
    const bool formOk = managedFile || m_form.isValid();
    if (profile.name.isEmpty() || !formOk || profile.providerId.isEmpty())
        return false;

    Pending pending;
    pending.kind = Kind::Save;
    if (profile.id.isNull()) {
        profile.id = QUuid::createUuid(); // known now: the password is written under it first
        if (managedFile)
            profile.values.insert(QStringLiteral("file"), dataFilePath(profile.id));
    } else if (const auto old = m_model.profile(profile.id)) {
        pending.previousMode = old->passwordMode;
        pending.hadHistory = old->recordHistory;
        if (!ConnectionPreflight::asksSecret(*old))
            pending.previousSshKind = ConnectionPreflight::secretKindOf(*old);
    }
    const bool touched = draft.value(QStringLiteral("passwordTouched")).toBool();
    pending.password = draft.value(QStringLiteral("password")).toString();
    pending.sshSecret = draft.value(QStringLiteral("sshSecret")).toString();
    const auto sshKind = ConnectionPreflight::secretKindOf(profile);
    if (sshKind && !ConnectionPreflight::asksSecret(profile) && m_backend.writeSecret
        && draft.value(QStringLiteral("sshSecretTouched")).toBool() && !pending.sshSecret.isEmpty())
        pending.sshWriteKind = sshKind;
    pending.profile = profile;
    const bool writePassword
        = profile.passwordMode == PasswordMode::Saved && touched && !pending.password.isEmpty();
    pending.stage = writePassword          ? Stage::WritingPassword
        : pending.sshWriteKind.has_value() ? Stage::WritingSshSecret
                                           : Stage::Storing;
    m_pending = std::move(pending);
    connectStore();
    emit savingChanged();

    if (writePassword) {
        // Keychain first: if it fails nothing is stored and the user can switch to "Ask every
        // time".
        m_backend.write(profile.id, std::exchange(m_pending->password, QString()));
    } else if (m_pending->stage == Stage::WritingSshSecret) {
        writeSshSecret();
    } else {
        storeNow(m_form.secretKeys());
    }
    return true;
}

void ConnectionController::writeSshSecret()
{
    if (!m_pending || !m_pending->sshWriteKind)
        return;
    m_pending->stage = Stage::WritingSshSecret;
    m_backend.writeSecret(m_pending->profile.id, *m_pending->sshWriteKind,
                          std::exchange(m_pending->sshSecret, QString()));
}

void ConnectionController::removeSshSecret(QUuid id, SecretKind kind)
{
    if (!m_backend.removeSecret)
        return;
    m_sshDeleting.insert(secretKey(id, kind));
    m_backend.removeSecret(id, kind);
}

void ConnectionController::storeNow(const QStringList &secretKeys)
{
    if (!m_pending)
        return;
    m_pending->stage = Stage::Storing;
    m_lastSecretKeys = secretKeys;
    m_model.store()->save(m_pending->profile, secretKeys);
}

void ConnectionController::endPending()
{
    m_pending.reset();
    emit savingChanged();
}

void ConnectionController::fail(const QString &message, const QString &detail, bool keychain)
{
    if (!m_pending)
        return;
    const Kind kind = m_pending->kind;
    endPending();
    if (kind == Kind::Save)
        emit saveFailed(message, detail, keychain);
    else
        setError(message, detail);
}

void ConnectionController::onPasswordWritten(QUuid id)
{
    if (!m_pending || m_pending->stage != Stage::WritingPassword || m_pending->profile.id != id)
        return;
    if (m_pending->sshWriteKind)
        writeSshSecret();
    else
        storeNow(m_form.secretKeys());
}

void ConnectionController::onSecretWritten(QUuid id, SecretKind kind)
{
    if (kind == SecretKind::Password || !m_pending || m_pending->stage != Stage::WritingSshSecret
        || m_pending->profile.id != id || m_pending->sshWriteKind != kind)
        return;
    storeNow(m_form.secretKeys());
}

void ConnectionController::onSecretDeleted(QUuid id, SecretKind kind)
{
    m_sshDeleting.remove(secretKey(id, kind));
}

void ConnectionController::onSecretFailed(QUuid id, SecretKind kind, const Error &error)
{
    if (kind == SecretKind::Password)
        return;
    if (m_pending && m_pending->stage == Stage::WritingSshSecret && m_pending->profile.id == id
        && m_pending->sshWriteKind == kind) {
        fail(error.message, error.detail, true);
    } else if (m_sshDeleting.remove(secretKey(id, kind))) {
        // The connection (or its old secret) is gone; the user is told the entry may remain.
        setError(error.message, error.detail);
    } // else a read for the tunnel: the preflight handles it
}

void ConnectionController::onStoreSaved(const ConnectionProfile &profile)
{
    if (const auto move = m_moves.constFind(profile.id);
        move != m_moves.cend() && *move == profile.folderId) {
        m_moves.erase(move);
        const auto folder = m_model.folder(profile.folderId);
        emit connectionMoved(toId(profile.id));
        emit announcement(folder ? tr("“%1” moved to folder %2").arg(profile.name, folder->name)
                                 : tr("“%1” moved to the top level").arg(profile.name));
    }
    if (!m_pending || m_pending->stage != Stage::Storing || m_pending->profile.id != profile.id)
        return;
    const Pending done = *m_pending;
    endPending();
    if (done.previousMode == PasswordMode::Saved && profile.passwordMode != PasswordMode::Saved) {
        m_backend.remove(profile.id); // the keychain entry no longer belongs to this mode
    }
    if (done.previousSshKind) {
        // The tunnel's secret stays only if it is still kept in the keychain under the same kind.
        const auto now = ConnectionPreflight::asksSecret(profile)
            ? std::nullopt
            : ConnectionPreflight::secretKindOf(profile);
        if (now != done.previousSshKind)
            removeSshSecret(profile.id, *done.previousSshKind);
    }
    if (done.kind == Kind::Duplicate) {
        emit connectionDuplicated(toId(profile.id));
    } else {
        emit connectionSaved(toId(profile.id));
        if (done.hadHistory && !profile.recordHistory)
            emit historyDisabled(toId(profile.id), profile.name);
    }
}

void ConnectionController::onStoreFailed(const Error &error)
{
    if (m_pending && m_pending->stage == Stage::Storing)
        fail(error.message, error.detail, false);
}

void ConnectionController::onStoreRemoved(const QUuid &id)
{
    const auto it = m_removing.constFind(id);
    if (it == m_removing.constEnd())
        return;
    const Removal removal = it.value();
    m_removing.erase(it);
    if (removal.mode == PasswordMode::Saved)
        m_backend.remove(id);
    if (removal.ssh) {
        removeSshSecret(id, SecretKind::SshPassword);
        removeSshSecret(id, SecretKind::SshPassphrase);
    }
    m_backend.forget(id);
    emit connectionRemoved(toId(id));
}

void ConnectionController::onPasswordDeleted(QUuid) { }

void ConnectionController::readPassword(QUuid id)
{
    m_externalReads.insert(id);
    m_backend.read(id);
}

void ConnectionController::onCredentialFailed(QUuid id, const Error &error)
{
    const bool external = m_externalReads.remove(id);
    if (external)
        emit passwordUnavailable(id, error);
    if (m_tree.onPasswordFailed(id, error) || external)
        return;
    if (m_pending && m_pending->stage == Stage::WritingPassword && m_pending->profile.id == id) {
        fail(error.message, error.detail, true);
    } else if (m_testReadId == id && !id.isNull()) {
        m_testReadId = QUuid();
        setTest(QStringLiteral("failed"), error.message, {}, error.detail);
    } else {
        // Deleting the keychain entry of a removed connection failed: the connection is gone,
        // the user is told the entry may remain.
        setError(error.message, error.detail);
    }
}

// ---- test connection ---------------------------------------------------------------------------

void ConnectionController::setTest(const QString &state, const QString &message,
                                   const QString &hint, const QString &detail)
{
    m_testState = state;
    m_testMessage = message;
    m_testHint = hint;
    m_testDetail = detail;
    emit testChanged();
}

bool ConnectionController::testConnection(const QVariantMap &draft)
{
    ensureRegistry();
    if (!m_form.isValid() || draft.value(QStringLiteral("providerId")).toString().isEmpty())
        return false;
    m_testProfile = profileFrom(draft);
    m_testPassword = draft.value(QStringLiteral("password")).toString();
    // The SSH secret: what is typed, or else the keychain / a prompt (the preflight's job) when
    // the connection is saved and keeps it there.
    m_testSshSecret.reset();
    if (ConnectionPreflight::usesSsh(m_testProfile)) {
        const bool typed = draft.value(QStringLiteral("sshSecretTouched")).toBool();
        const bool kept = !ConnectionPreflight::asksSecret(m_testProfile)
            && !m_testProfile.id.isNull() && m_model.profile(m_testProfile.id).has_value();
        if (typed)
            m_testSshSecret = draft.value(QStringLiteral("sshSecret")).toString();
        else if (!kept && !ConnectionPreflight::asksSecret(m_testProfile))
            m_testSshSecret = QString();
    }
    setTest(QStringLiteral("testing"));
    const bool touched = draft.value(QStringLiteral("passwordTouched")).toBool();
    const bool saved = m_testProfile.passwordMode == PasswordMode::Saved && !touched
        && !m_testProfile.id.isNull() && m_model.profile(m_testProfile.id).has_value();
    if (saved) {
        // The password field is untouched: the real one is in the keychain.
        m_testReadId = m_testProfile.id;
        m_backend.read(m_testReadId);
    } else {
        runTest(Secrets { std::exchange(m_testPassword, QString()) });
    }
    return true;
}

void ConnectionController::onPasswordRead(QUuid id, QString password)
{
    m_tree.onPasswordRead(id, password);
    if (m_externalReads.remove(id))
        emit passwordAvailable(id, password);
    if (m_testReadId.isNull() || id != m_testReadId)
        return;
    m_testReadId = QUuid();
    m_testPassword = std::move(password);
    runTest(Secrets { std::exchange(m_testPassword, QString()) });
}

// The tunnel's secret and host key come first; the tester gets them through onPreflightReady().
void ConnectionController::runTest(const Secrets &secrets)
{
    if (!ConnectionPreflight::usesSsh(m_testProfile)) {
        m_tester.test(m_testProfile, secrets);
        return;
    }
    m_testPreflight = m_preflight.begin(m_testProfile, secrets.password, true,
                                        std::exchange(m_testSshSecret, std::nullopt));
}

void ConnectionController::onPreflightReady(int request, const Secrets &secrets)
{
    if (request != m_testPreflight || m_testState != QLatin1String("testing"))
        return;
    m_testPreflight = 0;
    m_tester.test(m_testProfile, secrets);
}

void ConnectionController::onPreflightFailed(int request, const Error &error)
{
    if (request != m_testPreflight)
        return;
    m_testPreflight = 0;
    if (m_testState == QLatin1String("testing"))
        setTest(QStringLiteral("failed"), error.message, hintForTest(error), error.detail);
}

QString ConnectionController::hintForTest(const Error &error) const
{
    if (ConnectionPreflight::isHostKeyError(error))
        return {};
    if (ConnectionPreflight::isSshAuthError(m_testProfile, error))
        return tr("Check the SSH user name and the password or the key.");
    return hintFor(error.kind);
}

void ConnectionController::cancelTest()
{
    m_testReadId = QUuid();
    if (m_testPreflight != 0) {
        m_preflight.cancel(m_testPreflight);
        m_testPreflight = 0;
    }
    if (m_testState == QLatin1String("testing")) {
        m_tester.cancel();
        setTest(QStringLiteral("idle")); // a read in flight has nothing to cancel
    }
}

void ConnectionController::resetTest()
{
    cancelTest();
    if (m_testState != QLatin1String("idle"))
        setTest(QStringLiteral("idle"));
}

// ---- delete, duplicate, open file --------------------------------------------------------------

void ConnectionController::remove(const QString &id)
{
    const QUuid uuid = QUuid::fromString(id);
    if (uuid.isNull())
        return;
    const auto profile = m_model.profile(uuid);
    // Unknown profile: still clear the keychain, in case an entry was left behind.
    m_removing.insert(
        uuid,
        profile ? Removal { profile->passwordMode, ConnectionPreflight::usesSsh(*profile) }
                : Removal { PasswordMode::Saved, true });
    connectStore();
    m_model.store()->remove(uuid);
}

void ConnectionController::duplicate(const QString &id)
{
    const auto source = m_model.profile(QUuid::fromString(id));
    if (!source || m_pending)
        return;
    Pending pending;
    pending.kind = Kind::Duplicate;
    pending.profile = *source;
    pending.profile.id = QUuid::createUuid();
    pending.profile.name = tr("%1 (copy)").arg(source->name);
    pending.profile.lastUsedAt.reset();
    m_pending = std::move(pending);
    connectStore();
    emit savingChanged();
    storeNow({}); // the password is deliberately not copied
}

void ConnectionController::openSqliteFile(const QUrl &file)
{
    ensureRegistry();
    const bool hasSqlite = std::ranges::any_of(m_registry.available(), [](const ProviderEntry &e) {
        return e.id == QLatin1String("sqlite");
    });
    if (!hasSqlite) {
        setError(tr("The SQLite engine is not available."), {});
        return;
    }
    const QString path = toLocalPath(file);
    if (path.isEmpty() || m_pending)
        return;
    // Opening a file that is already saved selects the saved connection.
    for (int i = 0; i < m_model.count(); ++i) {
        const QModelIndex row = m_model.index(i);
        if (m_model.data(row, ConnectionListModel::ProviderIdRole).toString()
            != QLatin1String("sqlite"))
            continue;
        const auto existing = m_model.profile(
            QUuid::fromString(m_model.data(row, ConnectionListModel::IdRole).toString()));
        if (existing && existing->values.value(QStringLiteral("file")).toString() == path) {
            emit connectionSaved(toId(existing->id));
            return;
        }
    }
    Pending pending;
    pending.kind = Kind::Open;
    pending.profile.id = QUuid::createUuid();
    pending.profile.name = QFileInfo(path).fileName();
    pending.profile.providerId = QStringLiteral("sqlite");
    pending.profile.values = { { QStringLiteral("file"), path } };
    m_pending = std::move(pending);
    connectStore();
    emit savingChanged();
    storeNow({});
}

// ---- folders -----------------------------------------------------------------------------------

QString ConnectionController::folderNameError(const QString &name, const QString &id) const
{
    const QString trimmed = name.trimmed();
    if (trimmed.isEmpty())
        return tr("Enter a name to continue.");
    const QUuid own = QUuid::fromString(id);
    const bool taken = std::ranges::any_of(m_model.folderList(), [&](const ConnectionFolder &f) {
        return f.id != own && f.name.compare(trimmed, Qt::CaseInsensitive) == 0;
    });
    return taken ? tr("There is already a folder with that name.") : QString();
}

void ConnectionController::saveFolder(const QString &id, const QString &name)
{
    ConnectionFolder folder;
    if (id.isEmpty())
        folder.id = QUuid::createUuid();
    else if (const auto known = m_model.folder(QUuid::fromString(id)))
        folder = *known;
    else
        return;
    folder.name = name.trimmed();
    m_folderTexts.insert(folder.id,
                         (id.isEmpty() ? tr("Folder “%1” created") : tr("Folder renamed to “%1”"))
                             .arg(folder.name));
    connectStore();
    m_model.store()->saveFolder(folder);
}

void ConnectionController::setFolderCollapsed(const QString &id, bool collapsed)
{
    auto folder = m_model.folder(QUuid::fromString(id));
    if (!folder)
        return;
    folder->collapsed = collapsed;
    connectStore();
    m_model.store()->saveFolder(*folder);
}

void ConnectionController::removeFolder(const QString &id)
{
    connectStore();
    m_model.store()->removeFolder(QUuid::fromString(id));
}

void ConnectionController::moveToFolder(const QString &connectionId, const QString &folderId)
{
    const auto profile = m_model.profile(QUuid::fromString(connectionId));
    const QUuid target = QUuid::fromString(folderId);
    if (!profile || profile->folderId == target)
        return;
    m_moves.insert(profile->id, target);
    connectStore();
    m_model.store()->moveToFolder(profile->id, target);
}

void ConnectionController::onFolderSaved(const ConnectionFolder &folder)
{
    const QString text = m_folderTexts.take(folder.id);
    if (text.isEmpty())
        return; // folded or unfolded
    emit folderSaved(toId(folder.id));
    emit announcement(text);
}

void ConnectionController::onFolderRemoved(const QUuid &id)
{
    emit folderRemoved(toId(id));
    emit announcement(tr("Folder deleted. Its connections are at the top level"));
}

void ConnectionController::onFolderFailed(const Error &error)
{
    m_folderTexts.clear();
    m_moves.clear();
    setError(error.message, error.detail);
}

void ConnectionController::setError(const QString &message, const QString &detail)
{
    m_errorMessage = message;
    m_errorDetail = detail;
    emit errorChanged();
}

QString ConnectionController::dataFilePath(const QUuid &id) const
{
    // Next to quarry.db, a folder that already exists.
    const QFileInfo store(m_databasePath.isEmpty() ? ConnectionStore::defaultDatabasePath()
                                                   : m_databasePath);
    return QDir::toNativeSeparators(
        store.absoluteDir().filePath(QStringLiteral("sheets-%1.db").arg(toId(id))));
}

QString ConnectionController::toLocalPath(const QUrl &url) const
{
    return QDir::toNativeSeparators(url.isLocalFile() ? url.toLocalFile() : url.toString());
}

void ConnectionController::clearError()
{
    if (!m_errorMessage.isEmpty() || !m_errorDetail.isEmpty())
        setError({}, {});
}

} // namespace quarry::ui
