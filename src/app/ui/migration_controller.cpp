#include "migration_controller.h"

#include <quarry/connection_store.h>

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>

namespace quarry::ui {

namespace {

constexpr QChar kScopeSeparator = QLatin1Char('\x1f');

MigrationSettings makeSettings(const QString &connectionId, const QString &database,
                               const QString &kind, const QString &folder, const QString &table,
                               const QString &phpPath = {}, const QString &projectRoot = {},
                               bool remote = false)
{
    MigrationSettings s;
    s.connectionId = QUuid::fromString(connectionId);
    s.database = database.trimmed();
    s.kind = kind;
    s.folder = remote ? folder.trimmed() : QDir::fromNativeSeparators(folder.trimmed());
    s.table = table.trimmed();
    s.phpPath = QDir::fromNativeSeparators(phpPath.trimmed());
    s.projectRoot = QDir::fromNativeSeparators(projectRoot.trimmed());
    s.remote = remote;
    return s;
}

// The messages of core's MigrationRunner are translated there with the context
// "quarry::MigrationRunner" through a helper that lupdate cannot follow, so they are listed here
// for it to put them in quarry_es.ts. Keep in step with src/core/src/migration_runner.cpp.
// NOLINTBEGIN(bugprone-suspicious-missing-comma): long messages continue on the next line
[[maybe_unused]] const char *const kRunnerMessages[] = {
    QT_TRANSLATE_NOOP("quarry::MigrationRunner",
                      "PHP was not found. Set its path in the connection's migrations settings."),
    QT_TRANSLATE_NOOP("quarry::MigrationRunner",
                      "Choose the migrations folder of the project first."),
    QT_TRANSLATE_NOOP("quarry::MigrationRunner",
                      "The project folder has no artisan file. Set the project root in the "
                      "connection's migrations settings."),
    QT_TRANSLATE_NOOP("quarry::MigrationRunner", "That is not a valid migration name."),
    QT_TRANSLATE_NOOP("quarry::MigrationRunner", "The migration took too long and was stopped."),
    QT_TRANSLATE_NOOP("quarry::MigrationRunner", "Time limit: %1 s"),
    QT_TRANSLATE_NOOP("quarry::MigrationRunner", "[output truncated]"),
    QT_TRANSLATE_NOOP("quarry::MigrationRunner", "PHP could not be started."),
    QT_TRANSLATE_NOOP("quarry::MigrationRunner",
                      "The database artisan uses could not be verified."),
    QT_TRANSLATE_NOOP("quarry::MigrationRunner",
                      "An ODBC connection cannot be matched with the project's database."),
    QT_TRANSLATE_NOOP("quarry::MigrationRunner",
                      "The project's database driver '%1' is not supported."),
    QT_TRANSLATE_NOOP("quarry::MigrationRunner",
                      "artisan uses the '%1' driver but this connection is of type '%2'."),
    QT_TRANSLATE_NOOP("quarry::MigrationRunner",
                      "artisan uses the SQLite file '%1' but this connection uses '%2'."),
    QT_TRANSLATE_NOOP(
        "quarry::MigrationRunner",
        "artisan uses database '%1' on host '%2' but this connection uses '%3' on '%4'."),
    QT_TRANSLATE_NOOP("quarry::MigrationRunner",
                      "artisan uses port %1 on host '%2' but this connection uses port %3."),
};
// NOLINTEND(bugprone-suspicious-missing-comma)

} // namespace

MigrationController::MigrationController(QObject *parent)
    : QObject(parent)
{
    connect(&m_runner, &MigrationRunner::targetResolved, this,
            &MigrationController::onTargetResolved);
    connect(&m_runner, &MigrationRunner::output, this, &MigrationController::onRunnerOutput);
    connect(&m_runner, &MigrationRunner::finished, this, &MigrationController::onRunnerFinished);
    connect(&m_runner, &MigrationRunner::cancelled, this, &MigrationController::onRunnerCancelled);
    connect(&m_runner, &MigrationRunner::failed, this, &MigrationController::onRunnerFailed);
}

// NOLINTNEXTLINE(clang-analyzer-cplusplus.NewDelete): QPointer false positive
MigrationController::~MigrationController() = default;

void MigrationController::setConnections(ConnectionController *connections)
{
    if (m_connections == connections)
        return;
    if (m_connections) {
        m_connections->tree()->disconnect(this);
        m_connections->preflight()->disconnect(this);
    }
    m_preflights.clear();
    m_connections = connections;
    if (m_connections) {
        connect(m_connections->tree(), &SchemaTreeModel::connectedChanged, this,
                &MigrationController::onConnected);
        connect(m_connections->preflight(), &ConnectionPreflight::ready, this,
                &MigrationController::onPreflightReady);
        connect(m_connections->preflight(), &ConnectionPreflight::failed, this,
                &MigrationController::onPreflightFailed);
        connect(m_connections->preflight(), &ConnectionPreflight::cancelled, this,
                &MigrationController::onPreflightCancelled);
    }
    emit connectionsChanged();
}

MigrationService *MigrationController::service()
{
    if (!m_service) {
        const QString path = m_connections ? m_connections->databasePath() : QString();
        m_service = std::make_unique<MigrationService>(
            path.isEmpty() ? quarry::ConnectionStore::defaultDatabasePath() : path);
        connect(m_service.get(), &MigrationService::settingsLoaded, this,
                [this](const QList<MigrationSettings> &list) {
                    const QStringList before = m_settings.keys();
                    m_settings.clear();
                    for (const MigrationSettings &s : list)
                        m_settings.insert(
                            scopeKey(s.connectionId.toString(QUuid::WithoutBraces), s.database), s);
                    for (const QString &scope : m_settings.keys() + before) // the tree grows (or
                        pushFeed(connectionOfScope(scope),
                                 databaseOfScope(scope)); // drops) folders
                    emit settingsChanged();
                    m_connected.clear(); // inspect whatever is already connected
                    onConnected();
                });
        connect(m_service.get(), &MigrationService::folderChecked, this,
                [this](quint64 id, int files) {
                    if (id != m_folderCheck)
                        return;
                    m_folderState = QStringLiteral("ok");
                    m_folderMessage = files == 0
                        ? tr("The folder can be read, but it has no migration files yet.")
                        : tr("Found %n migration file(s).", nullptr, files);
                    emit folderChanged();
                });
        connect(m_service.get(), &MigrationService::folderCheckFailed, this,
                [this](quint64 id, const Error &e) {
                    if (id != m_folderCheck)
                        return;
                    m_folderState = QStringLiteral("failed");
                    m_folderMessage = e.message;
                    emit folderChanged();
                });
        connect(m_service.get(), &MigrationService::inspected, this,
                &MigrationController::onInspected);
        connect(m_service.get(), &MigrationService::inspectionFailed, this,
                &MigrationController::onFailed);
        connect(m_service.get(), &MigrationService::sourceRead, this,
                &MigrationController::onSourceRead);
        connect(m_service.get(), &MigrationService::sourceFailed, this,
                &MigrationController::onSourceFailed);
    }
    return m_service.get();
}

void MigrationController::start()
{
    if (m_started)
        return;
    m_started = true;
    service()->loadSettings();
}

QVariantList MigrationController::kinds() const
{
    QVariantList list { QVariantMap { { QStringLiteral("id"), QString() },
                                      { QStringLiteral("name"), tr("None") },
                                      { QStringLiteral("usesTable"), false },
                                      { QStringLiteral("defaultTable"), QString() } } };
    for (const IMigrationSource *s : migrationSources())
        list.append(QVariantMap { { QStringLiteral("id"), s->id() },
                                  { QStringLiteral("name"), s->displayName() },
                                  { QStringLiteral("usesTable"), s->usesTable() },
                                  { QStringLiteral("defaultTable"), s->defaultTable() } });
    return list;
}

QVariantMap MigrationController::settingsOf(const QString &connectionId,
                                            const QString &database) const
{
    const MigrationSettings s = m_settings.value(scopeKey(connectionId, database));
    return { { QStringLiteral("kind"), s.kind },
             { QStringLiteral("folder"), s.remote ? s.folder : QDir::toNativeSeparators(s.folder) },
             { QStringLiteral("table"), s.table },
             { QStringLiteral("phpPath"), QDir::toNativeSeparators(s.phpPath) },
             { QStringLiteral("projectRoot"), QDir::toNativeSeparators(s.projectRoot) },
             { QStringLiteral("remote"), s.remote } };
}

bool MigrationController::connectionUsesSsh(const QString &connectionId) const
{
    if (!m_connections || connectionId.isEmpty())
        return false;
    const auto profile = m_connections->model()->profile(QUuid::fromString(connectionId));
    return profile && ConnectionPreflight::usesSsh(*profile);
}

QVariantMap MigrationController::checkEnvironment(const QString &kind, const QString &folder,
                                                  const QString &phpPath,
                                                  const QString &projectRoot) const
{
    const MigrationSettings s = makeSettings({}, {}, kind, folder, {}, phpPath, projectRoot);
    QVariantMap out { { QStringLiteral("phpText"), QString() },
                      { QStringLiteral("phpError"), QString() },
                      { QStringLiteral("rootText"), QString() },
                      { QStringLiteral("rootError"), QString() } };
    out[QStringLiteral("phpText")] = s.phpPath.isEmpty()
        ? tr("Using php from the PATH")
        : tr("Using %1").arg(QDir::toNativeSeparators(s.phpPath));
    QString root;
    if (!s.projectRoot.isEmpty())
        root = QDir::cleanPath(QFileInfo(s.projectRoot).absoluteFilePath());
    else if (QDir::isAbsolutePath(s.folder))
        root = QDir::cleanPath(s.folder + QStringLiteral("/../.."));
    out[QStringLiteral("rootText")] = root.isEmpty()
        ? tr("Project root: two levels above the migrations folder")
        : tr("Project root: %1").arg(QDir::toNativeSeparators(root));
    if (kind.isEmpty() || root.isEmpty())
        return out;
    // Not blocking: the buttons of a migration say what is missing when it matters.
    if (const auto env = MigrationRunner::resolve(s); !env) {
        // resolve() checks php first. Its error names the php it looked for in `detail`; anything
        // else is about the project. The project is checked again with a php that exists (this
        // very program, never started: resolve() only looks at the disk).
        if (env.error().detail == (s.phpPath.isEmpty() ? QStringLiteral("php") : s.phpPath))
            out[QStringLiteral("phpError")] = env.error().message;
        MigrationSettings withPhp = s;
        withPhp.phpPath = QDir::fromNativeSeparators(QCoreApplication::applicationFilePath());
        if (const auto project = MigrationRunner::resolve(withPhp); !project)
            out[QStringLiteral("rootError")] = project.error().message;
    }
    return out;
}

bool MigrationController::isConfigured(const QString &connectionId, const QString &database) const
{
    return m_settings.contains(scopeKey(connectionId, database));
}

bool MigrationController::isConfiguredAny(const QString &connectionId) const
{
    return !databasesOf(connectionId).isEmpty();
}

int MigrationController::pendingOf(const QString &connectionId, const QString &database) const
{
    return m_counts.value(scopeKey(connectionId, database), -1);
}

QVariantMap MigrationController::pendingCounts() const
{
    QVariantMap out;
    for (auto it = m_counts.cbegin(); it != m_counts.cend(); ++it) {
        const QString id = connectionOfScope(it.key());
        out.insert(id, out.value(id).toInt() + it.value());
    }
    return out;
}

QString MigrationController::scopeKey(const QString &connectionId, const QString &database)
{
    return connectionId + kScopeSeparator + database.trimmed();
}

QString MigrationController::connectionOfScope(const QString &scope)
{
    return scope.left(scope.indexOf(kScopeSeparator));
}

QString MigrationController::databaseOfScope(const QString &scope)
{
    return scope.mid(scope.indexOf(kScopeSeparator) + 1);
}

QStringList MigrationController::databasesOf(const QString &connectionId) const
{
    QStringList out;
    for (auto it = m_settings.cbegin(); it != m_settings.cend(); ++it) {
        if (connectionOfScope(it.key()) == connectionId)
            out.append(it->database);
    }
    return out;
}

QString MigrationController::validate(const QString &kind, const QString &folder,
                                      const QString &table, bool remote) const
{
    if (kind.isEmpty())
        return {};
    const IMigrationSource *source = findMigrationSource(kind);
    if (source == nullptr)
        return tr("Choose the type of project.");
    const auto error = source->validate(makeSettings({}, {}, kind, folder, table, {}, {}, remote));
    return error ? error->message : QString();
}

void MigrationController::cancelFolderPreflight()
{
    for (auto it = m_preflights.begin(); it != m_preflights.end();) {
        if (it->kind == PendingPreflight::Kind::CheckFolder) {
            if (m_connections)
                m_connections->preflight()->cancel(it.key());
            it = m_preflights.erase(it);
        } else {
            ++it;
        }
    }
}

void MigrationController::cancelPreflightsForScope(const QString &scope)
{
    for (auto it = m_preflights.begin(); it != m_preflights.end();) {
        if (it->kind != PendingPreflight::Kind::CheckFolder
            && scopeKey(it->connectionId, it->database) == scope) {
            if (m_connections)
                m_connections->preflight()->cancel(it.key());
            it = m_preflights.erase(it);
        } else {
            ++it;
        }
    }
}

bool MigrationController::hasPendingInspectPreflight(const QString &scope) const
{
    for (auto it = m_preflights.cbegin(); it != m_preflights.cend(); ++it) {
        if (it->kind == PendingPreflight::Kind::Inspect
            && scopeKey(it->connectionId, it->database) == scope)
            return true;
    }
    return false;
}

void MigrationController::checkFolder(const QString &kind, const QString &folder,
                                      const QString &table, bool remote,
                                      const QString &connectionId)
{
    cancelFolderPreflight();
    if (kind.isEmpty()) {
        resetFolderCheck();
        return;
    }
    const MigrationSettings s = makeSettings({}, {}, kind, folder, table, {}, {}, remote);
    if (!remote) {
        m_folderCheck = service()->checkFolder(s);
        m_folderState = QStringLiteral("checking");
        m_folderMessage = tr("Checking the folder…");
        emit folderChanged();
        return;
    }
    const auto profile = m_connections && !connectionId.isEmpty()
        ? m_connections->model()->profile(QUuid::fromString(connectionId))
        : std::nullopt;
    const SshTunnelConfig tunnel
        = profile ? SshTunnelConfig::fromValues(profile->values) : SshTunnelConfig {};
    if (!profile || !tunnel.enabled) {
        m_folderCheck = 0;
        m_folderState = QStringLiteral("deferred");
        m_folderMessage = tr("The remote folder will be checked when you connect.");
        emit folderChanged();
        return;
    }
    m_folderCheck = 0;
    m_folderState = QStringLiteral("checking");
    m_folderMessage = tr("Checking the folder…");
    emit folderChanged();
    const int req = m_connections->preflight()->begin(*profile, {}, false);
    m_preflights.insert(
        req,
        PendingPreflight { PendingPreflight::Kind::CheckFolder, connectionId, {}, {}, s, tunnel });
}

void MigrationController::resetFolderCheck()
{
    cancelFolderPreflight();
    m_folderCheck = 0;
    m_folderState = QStringLiteral("idle");
    m_folderMessage.clear();
    emit folderChanged();
}

void MigrationController::saveSettings(const QString &connectionId, const QString &database,
                                       const QString &kind, const QString &folder,
                                       const QString &table, const QString &phpPath,
                                       const QString &projectRoot, bool remote)
{
    const MigrationSettings s
        = makeSettings(connectionId, database, kind, folder, table, phpPath, projectRoot, remote);
    if (s.connectionId.isNull())
        return;
    const QString scope = scopeKey(connectionId, s.database);
    if (s.isEnabled() && validate(kind, folder, table, remote).isEmpty())
        m_settings.insert(scope, s);
    else
        m_settings.remove(scope);
    service()->saveSettings(
        m_settings.value(scope, makeSettings(connectionId, s.database, {}, {}, {})));
    cancelPreflightsForScope(scope);
    if (const auto it = m_requests.find(scope); it != m_requests.end()) {
        service()->cancel(*it);
        m_requests.erase(it);
    }
    m_reports.remove(scope);
    m_failures.remove(scope);
    emit reportsChanged();
    if (m_counts.remove(scope) > 0)
        emit countsChanged();
    emit settingsChanged();
    pushFeed(connectionId, s.database);
    if (m_connected.contains(connectionId))
        inspect(connectionId, s.database);
}

void MigrationController::inspect(const QString &connectionId, const QString &database)
{
    const QString scope = scopeKey(connectionId, database);
    const auto settings = m_settings.constFind(scope);
    if (settings == m_settings.cend()) {
        pushFeed(connectionId, database);
        return;
    }
    cancelPreflightsForScope(scope);
    if (const auto it = m_requests.find(scope); it != m_requests.end())
        service()->cancel(*it);
    Session *session = nullptr;
    if (m_connections) {
        SchemaTreeModel *tree = m_connections->tree();
        if (tree->ensureSession(connectionId) == SchemaTreeModel::Access::Connected)
            session = tree->metadataSession(connectionId);
    }
    const auto profile = m_connections
        ? m_connections->model()->profile(QUuid::fromString(connectionId))
        : std::nullopt;
    if (session == nullptr || !profile) {
        // ensureSession() may be opening it: onConnected() reads the migrations once it is.
        m_requests.remove(scope);
        pushFeed(connectionId, database);
        return;
    }
    if (settings->remote) {
        m_requests.remove(scope);
        const SshTunnelConfig tunnel = SshTunnelConfig::fromValues(profile->values);
        if (!tunnel.enabled) {
            m_reports.remove(scope);
            m_failures.insert(scope,
                              tr("Remote migrations require an SSH tunnel on this connection."));
            if (m_counts.remove(scope) > 0)
                emit countsChanged();
            pushFeed(connectionId, database);
            emit reportsChanged();
            return;
        }
        const int req = m_connections->preflight()->begin(*profile, {}, false);
        m_preflights.insert(
            req,
            PendingPreflight {
                PendingPreflight::Kind::Inspect, connectionId, database, {}, *settings, tunnel });
        pushFeed(connectionId, database);
        return;
    }
    // The session is open, so the plugin is loaded; without it the inspection runs without dialect.
    IDatabaseProvider *provider = m_connections->providerNow(profile->providerId);
    m_requests.insert(scope,
                      service()->inspect(session, *settings,
                                         provider != nullptr ? &provider->dialect() : nullptr,
                                         profile->providerId));
    pushFeed(connectionId, database);
}

void MigrationController::onConnected()
{
    if (!m_connections)
        return;
    const QStringList now = m_connections->tree()->connectedIds();
    for (const QString &id : now) {
        if (m_connected.contains(id))
            continue;
        for (const QString &database : databasesOf(id))
            inspect(id, database);
    }
    for (const QString &id : std::as_const(m_connected)) {
        if (now.contains(id))
            continue;
        // Disconnected: what was read is no longer what the tree shows.
        for (const QString &database : databasesOf(id)) {
            const QString scope = scopeKey(id, database);
            cancelPreflightsForScope(scope);
            if (const auto it = m_requests.find(scope); it != m_requests.end()) {
                service()->cancel(*it);
                m_requests.erase(it);
            }
            m_reports.remove(scope);
            m_failures.remove(scope);
            if (m_counts.remove(scope) > 0)
                emit countsChanged();
            pushFeed(id, database);
        }
        emit reportsChanged();
    }
    m_connected = now;
    emit availabilityChanged();
}

QString MigrationController::scopeOfRequest(quint64 id) const
{
    for (auto it = m_requests.cbegin(); it != m_requests.cend(); ++it) {
        if (it.value() == id)
            return it.key();
    }
    return {};
}

void MigrationController::onInspected(quint64 id, const MigrationReport &report)
{
    const QString scope = scopeOfRequest(id);
    if (scope.isEmpty())
        return;
    m_requests.remove(scope);
    m_failures.remove(scope);
    m_reports.insert(scope, report);
    m_counts.insert(scope, report.pending);
    emit countsChanged();
    pushFeed(connectionOfScope(scope), databaseOfScope(scope));
    emit reportsChanged();
}

void MigrationController::onFailed(quint64 id, const Error &error)
{
    const QString scope = scopeOfRequest(id);
    if (scope.isEmpty())
        return;
    m_requests.remove(scope);
    m_reports.remove(scope);
    m_failures.insert(scope, error.message);
    if (m_counts.remove(scope) > 0)
        emit countsChanged();
    pushFeed(connectionOfScope(scope), databaseOfScope(scope));
    emit reportsChanged();
}

void MigrationController::pushFeed(const QString &connectionId, const QString &database)
{
    if (!m_connections)
        return;
    const QString scope = scopeKey(connectionId, database);
    MigrationFeed feed;
    if (m_settings.contains(scope)) {
        if (const auto report = m_reports.constFind(scope); report != m_reports.cend()) {
            feed.state = MigrationFeed::State::Ready;
            feed.report = *report;
        } else if (m_requests.contains(scope) || hasPendingInspectPreflight(scope)) {
            feed.state = MigrationFeed::State::Reading;
        } else if (const auto failure = m_failures.constFind(scope); failure != m_failures.cend()) {
            feed.state = MigrationFeed::State::Failed;
            feed.message = *failure;
        } else {
            feed.state = MigrationFeed::State::NotRead;
        }
    }
    m_connections->tree()->setMigrations(connectionId, database, feed);
}

QVariantMap MigrationController::entryOf(const QString &connectionId, const QString &database,
                                         const QString &name) const
{
    QVariantMap out { { QStringLiteral("found"), false } };
    const auto report = m_reports.constFind(scopeKey(connectionId, database));
    if (report == m_reports.cend())
        return out;
    for (const MigrationEntry &e : report->entries) {
        if (e.name != name)
            continue;
        out.insert(QStringLiteral("found"), true);
        out.insert(QStringLiteral("state"),
                   e.state == MigrationState::Applied      ? QStringLiteral("applied")
                       : e.state == MigrationState::Orphan ? QStringLiteral("orphan")
                                                           : QStringLiteral("pending"));
        out.insert(QStringLiteral("batch"), e.batch.value_or(-1));
        break;
    }
    return out;
}

// ---- the code of a migration ------------------------------------------------------------------

QString MigrationController::sourceKey(const QString &connectionId, const QString &database,
                                       const QString &name)
{
    return scopeKey(connectionId, database) + QLatin1Char('/') + name;
}

void MigrationController::readSource(const QString &connectionId, const QString &database,
                                     const QString &name)
{
    const QString key = sourceKey(connectionId, database, name);
    const auto settings = m_settings.constFind(scopeKey(connectionId, database));
    if (settings == m_settings.cend()) {
        m_sources[key] = Source {
            QStringLiteral("failed"), {}, tr("This database has no migrations configured."), {}, 0
        };
        emit sourceChanged(connectionId, database, name);
        return;
    }
    Source &source = m_sources[key];
    if (source.state == QLatin1String("loading"))
        return;
    if (settings->remote) {
        const auto profile = m_connections
            ? m_connections->model()->profile(QUuid::fromString(connectionId))
            : std::nullopt;
        const SshTunnelConfig tunnel
            = profile ? SshTunnelConfig::fromValues(profile->values) : SshTunnelConfig {};
        if (!profile || !tunnel.enabled) {
            source = Source { QStringLiteral("failed"),
                              {},
                              tr("Remote migrations require an SSH tunnel on this connection."),
                              {},
                              0 };
            emit sourceChanged(connectionId, database, name);
            return;
        }
        source = Source { QStringLiteral("loading"), {}, {}, {}, 0 };
        emit sourceChanged(connectionId, database, name);
        const int req = m_connections->preflight()->begin(*profile, {}, false);
        m_preflights.insert(req,
                            PendingPreflight { PendingPreflight::Kind::ReadSource, connectionId,
                                               database, name, *settings, tunnel });
        return;
    }
    source
        = Source { QStringLiteral("loading"), {}, {}, {}, service()->readSource(*settings, name) };
    emit sourceChanged(connectionId, database, name);
}

void MigrationController::onPreflightReady(int request, const Secrets &secrets)
{
    const auto it = m_preflights.find(request);
    if (it == m_preflights.end())
        return;
    const PendingPreflight pending = std::move(it.value());
    m_preflights.erase(it);
    if (!m_connections)
        return;
    const RemoteMigrationContext remote { pending.tunnel, secrets,
                                          m_connections->registry().knownHosts() };
    switch (pending.kind) {
    case PendingPreflight::Kind::CheckFolder:
        m_folderCheck = service()->checkFolder(pending.settings, remote);
        break;
    case PendingPreflight::Kind::Inspect: {
        const QString scope = scopeKey(pending.connectionId, pending.database);
        Session *session = nullptr;
        SchemaTreeModel *tree = m_connections->tree();
        if (tree->ensureSession(pending.connectionId) == SchemaTreeModel::Access::Connected)
            session = tree->metadataSession(pending.connectionId);
        const auto profile
            = m_connections->model()->profile(QUuid::fromString(pending.connectionId));
        if (session == nullptr || !profile) {
            pushFeed(pending.connectionId, pending.database);
            return;
        }
        IDatabaseProvider *provider = m_connections->providerNow(profile->providerId);
        m_requests.insert(scope,
                          service()->inspect(session, pending.settings,
                                             provider != nullptr ? &provider->dialect() : nullptr,
                                             profile->providerId, remote));
        pushFeed(pending.connectionId, pending.database);
        break;
    }
    case PendingPreflight::Kind::ReadSource: {
        const QString key = sourceKey(pending.connectionId, pending.database, pending.name);
        auto src = m_sources.find(key);
        if (src == m_sources.end() || src->state != QLatin1String("loading"))
            return;
        src->request = service()->readSource(pending.settings, pending.name, remote);
        break;
    }
    }
}

void MigrationController::onPreflightFailed(int request, const Error &error)
{
    const auto it = m_preflights.find(request);
    if (it == m_preflights.end())
        return;
    const PendingPreflight pending = std::move(it.value());
    m_preflights.erase(it);
    switch (pending.kind) {
    case PendingPreflight::Kind::CheckFolder:
        m_folderCheck = 0;
        m_folderState = QStringLiteral("deferred");
        m_folderMessage = tr("Connect or test the SSH tunnel first to verify the remote folder.");
        emit folderChanged();
        break;
    case PendingPreflight::Kind::Inspect: {
        const QString scope = scopeKey(pending.connectionId, pending.database);
        m_reports.remove(scope);
        m_failures.insert(scope, error.message);
        if (m_counts.remove(scope) > 0)
            emit countsChanged();
        pushFeed(pending.connectionId, pending.database);
        emit reportsChanged();
        break;
    }
    case PendingPreflight::Kind::ReadSource: {
        const QString key = sourceKey(pending.connectionId, pending.database, pending.name);
        auto src = m_sources.find(key);
        if (src == m_sources.end())
            return;
        src->state = QStringLiteral("failed");
        src->message = error.message;
        src->detail = error.detail;
        src->request = 0;
        emit sourceChanged(pending.connectionId, pending.database, pending.name);
        break;
    }
    }
}

void MigrationController::onPreflightCancelled(int request)
{
    onPreflightFailed(
        request, { ErrorKind::Cancelled, tr("SSH authentication was cancelled."), {}, {}, {} });
}

QVariantMap MigrationController::sourceOf(const QString &connectionId, const QString &database,
                                          const QString &name) const
{
    QVariantMap out { { QStringLiteral("state"), QStringLiteral("none") },
                      { QStringLiteral("text"), QString() },
                      { QStringLiteral("message"), QString() },
                      { QStringLiteral("detail"), QString() },
                      { QStringLiteral("file"), QString() },
                      { QStringLiteral("definition"), QStringLiteral("PHP") } };
    const auto settings = m_settings.constFind(scopeKey(connectionId, database));
    if (settings != m_settings.cend()) {
        if (const IMigrationSource *source = findMigrationSource(settings->kind)) {
            out.insert(QStringLiteral("file"),
                       QFileInfo(source->filePath(*settings, name)).fileName());
            out.insert(QStringLiteral("definition"), source->highlightingDefinition());
        }
    }
    const auto it = m_sources.constFind(sourceKey(connectionId, database, name));
    if (it != m_sources.cend()) {
        out.insert(QStringLiteral("state"), it->state);
        out.insert(QStringLiteral("text"), it->text);
        out.insert(QStringLiteral("message"), it->message);
        out.insert(QStringLiteral("detail"), it->detail);
    }
    return out;
}

void MigrationController::releaseSource(const QString &connectionId, const QString &database,
                                        const QString &name)
{
    m_sources.remove(sourceKey(connectionId, database, name));
    // The tab is gone: what its run showed goes with it, unless the process is still going.
    const auto it = m_runs.find(sourceKey(connectionId, database, name));
    if (it != m_runs.end()) {
        // NOLINTNEXTLINE(clang-analyzer-cplusplus.NewDelete): QPointer false positive
        it->second.messages = nullptr;
        if (!isRunning(connectionId, database, name)
            && it->second.state != QLatin1String("awaitingConfirm"))
            m_runs.erase(it);
    }
}

void MigrationController::onSourceRead(quint64 id, const QUuid &connectionId,
                                       const QString &database, const QString &name,
                                       const QString &text)
{
    const QString cid = connectionId.toString(QUuid::WithoutBraces);
    const auto it = m_sources.find(sourceKey(cid, database, name));
    if (it == m_sources.end() || it->request != id)
        return; // closed meanwhile, or asked again
    it->state = QStringLiteral("ready");
    it->text = text;
    emit sourceChanged(cid, database, name);
}

void MigrationController::onSourceFailed(quint64 id, const QUuid &connectionId,
                                         const QString &database, const QString &name,
                                         const Error &error)
{
    const QString cid = connectionId.toString(QUuid::WithoutBraces);
    const auto it = m_sources.find(sourceKey(cid, database, name));
    if (it == m_sources.end() || it->request != id)
        return;
    it->state = QStringLiteral("failed");
    it->message = error.message;
    it->detail = error.detail;
    emit sourceChanged(cid, database, name);
}

} // namespace quarry::ui
