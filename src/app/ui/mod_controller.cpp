#include "mod_controller.h"

#include "quarry/cli/cli.h"
#include "quarry/config_dir.h"

#include <QClipboard>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

#include <algorithm>

namespace quarry::ui {

using quarry::mods::ModHost;
using quarry::mods::ModPermission;
using quarry::mods::ModState;

namespace {

constexpr auto kPermissionsFile = "mods.json";

// {"version": 1, "mods": {"acme.demo": ["schema.read", ...]}}
QHash<QString, QStringList> readAccepted(const QString &path)
{
    QHash<QString, QStringList> out;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return out;
    const QJsonObject mods
        = QJsonDocument::fromJson(file.readAll()).object().value(QStringLiteral("mods")).toObject();
    for (auto it = mods.begin(); it != mods.end(); ++it) {
        QStringList ids;
        for (const auto &v : it.value().toArray())
            ids << v.toString();
        ids.sort();
        out.insert(it.key(), ids);
    }
    return out;
}

bool writeAccepted(const QString &dir, const QString &path,
                   const QHash<QString, QStringList> &accepted)
{
    QJsonObject mods;
    for (auto it = accepted.begin(); it != accepted.end(); ++it)
        mods.insert(it.key(), QJsonArray::fromStringList(it.value()));
    QDir().mkpath(dir);
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly)
        && file.write(QJsonDocument(QJsonObject { { QStringLiteral("version"), 1 },
                                                  { QStringLiteral("mods"), mods } })
                          .toJson(QJsonDocument::Indented))
        >= 0
        && file.commit();
}

} // namespace

ModController::ModController(QObject *parent)
    : QObject(parent)
    , m_host(new ModHost(this))
    , m_list(new ModListModel(this))
    , m_log(new ModLogModel(this))
{
    m_io.setMaxThreadCount(1);
    m_noticeTimer.setSingleShot(true);
    m_noticeTimer.setInterval(kNoticeMs);
    connect(&m_noticeTimer, &QTimer::timeout, this, &ModController::dismissNotice);

    m_list->setHost(m_host);
    m_log->setHost(m_host);
    m_host->setSchemaProvider([this] { return schemaSnapshot(); });
    m_host->setResultsProvider([this] { return resultsSnapshot(); });

    connect(m_host, &ModHost::commandsChanged, this, &ModController::onCommandsChanged);
    connect(m_host, &ModHost::extensionsChanged, this, &ModController::onCommandsChanged);
    connect(m_host, &ModHost::modDisabled, this, &ModController::onModDisabled);
    connect(m_host, &ModHost::notification, this, &ModController::onNotification);
    connect(m_host, &ModHost::queryProposed, this, &ModController::onQueryProposed);
    connect(m_host, &ModHost::clipboardRequested, this, &ModController::onClipboardRequested);
}

ModController::~ModController()
{
    m_io.waitForDone();
}

void ModController::setTabs(EditorTabsModel *tabs)
{
    if (m_tabs == tabs)
        return;
    m_tabs = tabs;
    emit tabsChanged();
}

void ModController::setQueries(QueryController *queries)
{
    if (m_queries == queries)
        return;
    m_queries = queries;
    emit queriesChanged();
}

void ModController::setCompletion(CompletionController *completion)
{
    if (m_completion == completion)
        return;
    m_completion = completion;
    emit completionChanged();
}

void ModController::setConfigDirectory(const QString &dir)
{
    if (m_configDirectory == dir)
        return;
    m_configDirectory = dir;
    emit configChanged();
}

QString ModController::permissionsFile() const
{
    const QString dir = m_dir.isEmpty() ? quarry::configDir() : m_dir;
    return dir + QLatin1Char('/') + QLatin1String(kPermissionsFile);
}

QString ModController::modsRoot() const
{
    return (m_dir.isEmpty() ? quarry::configDir() : m_dir) + QLatin1String("/mods");
}

void ModController::attach(CommandRegistry *commands, ThemeManager *theme)
{
    // NOLINTNEXTLINE(clang-analyzer-cplusplus.NewDelete): QPointer false positive
    m_registry = commands;
    m_theme = theme;
    rebuildCommands();
}

// ---- startup -----------------------------------------------------------------------------------

// NOLINTBEGIN(clang-analyzer-cplusplus.NewDelete): QPointer false positive
void ModController::start()
{
    if (m_started)
        return;
    m_started = true;
    m_dir = m_configDirectory.isEmpty() ? quarry::configDir() : QDir::cleanPath(m_configDirectory);
    rescan();

    // shortcut: the manifests are read in the UI thread (a few small files, no code runs); move
    // ModHost::discover to the pool if folders with many mods make the first seconds stutter.
    const QString dir = m_dir;
    const QString file = permissionsFile();
    QPointer<ModController> self(this);
    m_io.start([self, dir, file] {
        quarry::cli::ensureAgentsFile(dir);
        const auto accepted = readAccepted(file);
        if (!self)
            return;
        QMetaObject::invokeMethod(
            self.data(),
            [self, accepted] {
                if (!self)
                    return;
                self->m_accepted = accepted;
                self->m_ready = true;
                emit self->readyChanged();
            },
            Qt::QueuedConnection);
    });
    emit startedChanged();
}

void ModController::writePermissions()
{
    const QString dir = m_dir;
    const QString file = permissionsFile();
    const auto accepted = m_accepted;
    m_io.start([dir, file, accepted] { writeAccepted(dir, file, accepted); });
}
// NOLINTEND(clang-analyzer-cplusplus.NewDelete)

void ModController::rescan()
{
    m_host->discover(modsRoot());
    m_list->reload();
    m_log->reload();
    setProblems(m_host->problems());
    rebuildCommands();
}

void ModController::setProblems(const QStringList &problems)
{
    if (problems == m_problems)
        return;
    m_problems = problems;
    emit problemsChanged();
}

// ---- activation --------------------------------------------------------------------------------

QString ModController::nameOf(const QString &modId) const
{
    const auto manifest = m_host->manifest(modId);
    return manifest ? manifest->name : modId;
}

QStringList ModController::currentPermissionIds(const QString &modId) const
{
    QStringList ids;
    if (const auto manifest = m_host->manifest(modId)) {
        for (const ModPermission permission : manifest->permissions)
            ids << quarry::mods::modPermissionId(permission);
    }
    ids.sort();
    return ids;
}

QStringList ModController::acceptedPermissions(const QString &modId) const
{
    return m_accepted.value(modId);
}

QVariantMap ModController::requestFor(const QString &modId) const
{
    const quarry::mods::ModActivationRequest request = m_host->activationRequest(modId);
    QVariantList permissions;
    for (const ModPermission permission : request.permissions) {
        const bool exposes = quarry::mods::modPermissionExposesData(permission);
        // A short phrase that goes with the icon, so the warning never depends on color.
        const QString warning = !exposes           ? QString()
            : permission == ModPermission::UiPanel ? tr("Runs code with the same access as Quarry")
                                                   : tr("Can read your data");
        permissions.append(QVariantMap {
            { QStringLiteral("id"), quarry::mods::modPermissionId(permission) },
            { QStringLiteral("description"), quarry::mods::modPermissionDescription(permission) },
            { QStringLiteral("exposesData"), exposes },
            { QStringLiteral("warning"), warning },
        });
    }
    const auto manifest = m_host->manifest(modId);
    return { { QStringLiteral("modId"), modId },
             { QStringLiteral("name"), request.name },
             { QStringLiteral("version"), manifest ? manifest->version : QString() },
             { QStringLiteral("description"), request.description },
             { QStringLiteral("permissions"), permissions } };
}

void ModController::activate(const QString &modId)
{
    if (!m_host->manifest(modId)) {
        say(tr("This mod is not installed."), true);
        return;
    }
    if (m_host->state(modId) == ModState::Active)
        return;
    // The same permissions as the user accepted before: no new question. Until mods.json is read,
    // or for a mod that was never accepted, the answer is asked.
    if (m_ready && m_accepted.contains(modId)
        && m_accepted.value(modId) == currentPermissionIds(modId)) {
        doActivate(modId);
        return;
    }
    emit permissionRequested(requestFor(modId));
}

void ModController::confirmActivation(const QString &modId)
{
    if (!m_host->manifest(modId))
        return;
    m_accepted.insert(modId, currentPermissionIds(modId));
    writePermissions();
    doActivate(modId);
}

void ModController::doActivate(const QString &modId)
{
    const QString name = nameOf(modId);
    if (m_host->activate(modId, true)) {
        say(tr("%1 activated").arg(name));
        return;
    }
    // A script that fails is reported by onModDisabled, with its reason.
    if (m_host->state(modId) != ModState::Disabled)
        say(tr("%1 could not be activated: %2").arg(name, m_host->lastError()), true);
}

void ModController::deactivate(const QString &modId)
{
    if (m_host->state(modId) != ModState::Active)
        return;
    m_host->deactivate(modId);
    say(tr("%1 deactivated").arg(nameOf(modId)));
}

void ModController::onModDisabled(const QString &modId, const QString &reason)
{
    const QString text = tr("%1 was turned off: %2").arg(nameOf(modId), reason);
    setNotice(text);
    say(text, true);
}

// ---- log ---------------------------------------------------------------------------------------

void ModController::clearLog(const QString &modId)
{
    m_host->clearLogs(modId);
    say(tr("Log cleared"));
}

void ModController::copyLog()
{
    if (QClipboard *clipboard = QGuiApplication::clipboard()) {
        clipboard->setText(m_log->filteredText());
        say(tr("Log copied to the clipboard"));
    }
}

// ---- what a mod asks for -----------------------------------------------------------------------

void ModController::onNotification(const QString &modId, const QString &text)
{
    const QString message = tr("%1: %2").arg(nameOf(modId), text);
    setNotice(message);
    say(message);
}

void ModController::onQueryProposed(const QString &modId, const QString &sql)
{
    if (!m_tabs) {
        say(tr("%1 proposed a query, but no editor is available.").arg(nameOf(modId)), true);
        return;
    }
    // A new tab with the text in it: nothing runs, and the user's own tabs stay as they are.
    m_tabs->openTabWithText(QString(), sql);
    const QString text
        = tr("%1 proposed a query. It is in a new tab and has not been run.").arg(nameOf(modId));
    setNotice(text);
    say(text);
}

void ModController::onClipboardRequested(const QString &modId, const QString &text)
{
    QClipboard *clipboard = QGuiApplication::clipboard();
    if (clipboard == nullptr)
        return;
    clipboard->setText(text);
    const QString message = tr("%1 copied text to the clipboard").arg(nameOf(modId));
    setNotice(message);
    say(message);
}

// ---- notices -----------------------------------------------------------------------------------

void ModController::say(const QString &text, bool assertive)
{
    emit announcement(text, assertive);
}

void ModController::setNotice(const QString &text)
{
    m_notice = text;
    emit noticeChanged();
    if (text.isEmpty())
        m_noticeTimer.stop();
    else
        m_noticeTimer.start(); // runs only while a notice is on show
}

void ModController::dismissNotice()
{
    if (!m_notice.isEmpty())
        setNotice(QString());
}

// ---- palette -----------------------------------------------------------------------------------

void ModController::onCommandsChanged()
{
    rebuildCommands();
}

void ModController::rebuildCommands()
{
    QMap<QString, Desired> desired;
    for (const auto &c : m_host->commands()) {
        desired.insert(QStringLiteral("mod.%1.%2").arg(c.modId, c.id),
                       { c.title, nameOf(c.modId), [this, modId = c.modId, id = c.id] {
                            m_host->invokeCommand(modId, id);
                        } });
    }
    bool themeStillThere = m_themeKey.isEmpty();
    const auto themes = m_host->themes();
    for (const auto &t : themes) {
        themeStillThere = themeStillThere || m_themeKey == t.modId + QLatin1Char('/') + t.id;
        desired.insert(
            QStringLiteral("theme.mod.%1.%2").arg(t.modId, t.id),
            { t.name, tr("Theme"), [this, modId = t.modId, id = t.id] { applyTheme(modId, id); } });
    }
    if (!themes.isEmpty() || !m_themeKey.isEmpty())
        desired.insert(QStringLiteral("theme.mod.default"),
                       { tr("Default"), tr("Theme"), [this] { restoreDefaultTheme(); } });
    // The mod that supplied the theme on show is gone: back to the normal one.
    if (!themeStillThere) {
        m_themeKey.clear();
        if (m_theme)
            m_theme->clearCustomTokens();
        say(tr("The mod's theme is no longer available. Back to the default theme."));
    }

    if (!m_registry)
        return;
    for (auto it = m_commands.begin(); it != m_commands.end();) {
        if (desired.contains(it.key())) {
            ++it;
            continue;
        }
        m_registry->unregisterCommand(it.key());
        // Not deleted at once: it may be the command that is running (a mod that fails ends here).
        it.value()->deleteLater();
        it = m_commands.erase(it);
    }
    for (auto it = desired.cbegin(); it != desired.cend(); ++it) {
        Command *command = m_commands.value(it.key(), nullptr);
        if (command == nullptr) {
            command = new Command(this);
            command->setCommandId(it.key());
            command->setTitle(it.value().title);
            command->setCategory(it.value().category);
            if (!m_registry->registerCommand(command)) {
                delete command;
                continue;
            }
            m_commands.insert(it.key(), command);
        }
        command->setTitle(it.value().title);
        command->setCategory(it.value().category);
        command->setCallback(it.value().run);
    }
}

} // namespace quarry::ui
