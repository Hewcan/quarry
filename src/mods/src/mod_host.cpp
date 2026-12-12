#include "quarry/mods/mod_host.h"

#include "mod_api.h"
#include "watchdog.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJSEngine>
#include <QJSValue>
#include <QMetaObject>

#include <algorithm>
#include <utility>

namespace quarry::mods {

namespace {

constexpr qint64 kMaxScriptBytes = 1
    << 20; // shortcut: one source file per mod, 1 MiB; raise if bundles appear
constexpr qint64 kMaxManifestBytes = 64 << 10;
constexpr qsizetype kMaxCommandsPerMod = 64;

QString tr(const char *text)
{
    return QCoreApplication::translate("ModHost", text);
}

// The mod only ever receives these frozen closures; `raw` (the QObject) stays unreachable.
const char *const kWrapperSource = R"JS(
(function (raw) {
    'use strict';
    function text(args) {
        return Array.prototype.map.call(args, function (a) {
            if (typeof a === 'string') return a;
            if (a instanceof Error) return a.toString();
            try { var s = JSON.stringify(a); return s === undefined ? String(a) : s; }
            catch (e) { return String(a); }
        }).join(' ');
    }
    function at(level) { return function () { raw.log(level, text(arguments)); }; }
    const api = Object.freeze({
        log: function (level, message) { raw.log(String(level), String(message)); },
        copyText: function (value) { raw.copyText(String(value)); },
        registerCommand: function (id, title, fn) { return raw.registerCommand(String(id), String(title), fn); },
        schema: function () { return raw.schema(); },
        results: function () { return raw.results(); },
        notify: function (text) { raw.notify(String(text)); },
        propose: function (sql) { raw.propose(String(sql)); },
        registerPanel: function (id, title, qml) { raw.registerPanel(String(id), String(title), String(qml)); },
        registerContextAction: function (id, title, target, fn) { return raw.registerContextAction(String(id), String(title), String(target), fn); },
        registerTheme: function (id, name, tokens) { raw.registerTheme(String(id), String(name), tokens); },
        registerShortcut: function (commandId, sequence) { raw.registerShortcut(String(commandId), String(sequence)); },
        apiVersion: %1
    });
    const console = Object.freeze({
        log: at('info'), info: at('info'), debug: at('info'), warn: at('warn'), error: at('error')
    });
    return { quarry: api, console: console };
})
)JS";

QString describeError(const QJSValue &error)
{
    const int line = error.property(QStringLiteral("lineNumber")).toInt();
    const QString message = error.toString();
    return line > 0 ? QStringLiteral("%1 (line %2)").arg(message).arg(line) : message;
}

// Reads a file inside `directory` (symlinks that leave it are refused).
std::optional<QByteArray> readInside(const QString &directory, const QString &relative,
                                     qint64 maxBytes, QString *error)
{
    const QFileInfo info(QDir(directory).filePath(relative));
    const QString canonicalDir = QDir(directory).canonicalPath();
    const QString canonicalFile = info.canonicalFilePath();
    if (canonicalFile.isEmpty() || !info.isFile()) {
        *error = QCoreApplication::translate("ModHost", "The mod's main file was not found.");
        return std::nullopt;
    }
    if (!canonicalFile.startsWith(canonicalDir + QLatin1Char('/'))) {
        *error
            = QCoreApplication::translate("ModHost", "The mod's main file is outside its folder.");
        return std::nullopt;
    }
    if (info.size() > maxBytes) {
        *error = QCoreApplication::translate("ModHost", "The mod's main file is too large.");
        return std::nullopt;
    }
    QFile file(canonicalFile);
    if (!file.open(QIODevice::ReadOnly)) {
        *error = tr("The mod's main file could not be read.");
        return std::nullopt;
    }
    return file.readAll();
}

} // namespace

struct ModHost::LoadedMod
{
    struct Command
    {
        QString id;
        QString title;
        QJSValue callback;
    };

    // Declaration order is destruction order backwards: callbacks (JS values) go before the engine.
    ModManifest manifest;
    std::unique_ptr<QJSEngine> engine;
    std::unique_ptr<ModApi> api;
    QList<Command> commands;
    QList<Command> contextCallbacks; // callbacks of `contextActions`, matched by id
    QList<ModPanel> panels;
    QList<ModContextAction> contextActions;
    QList<ModTheme> themes;
    QList<ModShortcut> shortcuts;
    bool userInvoked = false;
};

ModHost::ModHost(QObject *parent)
    : QObject(parent)
{ }

ModHost::~ModHost() = default;

void ModHost::setTimeLimit(std::chrono::milliseconds limit)
{
    m_limit = limit;
}

void ModHost::setSchemaProvider(std::function<QVariant()> provider)
{
    m_schemaProvider = std::move(provider);
}

void ModHost::setResultsProvider(std::function<QVariant()> provider)
{
    m_resultsProvider = std::move(provider);
}

int ModHost::discover(const QString &root)
{
    m_problems.clear();
    std::map<QString, ModManifest> found;
    const QDir rootDir(root);
    const QStringList folders = rootDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    for (const QString &folder : folders) {
        const QString directory = rootDir.filePath(folder);
        QString error;
        const std::optional<QByteArray> json
            = readInside(directory, QStringLiteral("mod.json"), kMaxManifestBytes, &error);
        if (!json) {
            // A folder without mod.json is not a mod; one with a broken file is worth reporting.
            if (QFileInfo::exists(QDir(directory).filePath(QStringLiteral("mod.json")))) {
                m_problems.append(QStringLiteral("%1: %2").arg(folder, error));
            }
            continue;
        }
        const ModManifestParse parsed = parseModManifest(*json, directory);
        if (!parsed.ok()) {
            m_problems.append(QStringLiteral("%1: %2").arg(folder, parsed.error));
            continue;
        }
        if (found.count(parsed.manifest.id) != 0) {
            m_problems.append(
                QStringLiteral("%1: %2").arg(folder, tr("Another mod already uses this id.")));
            continue;
        }
        found.emplace(parsed.manifest.id, parsed.manifest);
    }

    // A running mod keeps the manifest whose permissions the user accepted.
    for (const auto &[id, mod] : m_loaded) {
        found.insert_or_assign(id, mod->manifest);
    }
    for (auto it = m_logs.begin(); it != m_logs.end();) {
        it = found.count(it->first) == 0 ? m_logs.erase(it) : std::next(it);
    }
    const int count = static_cast<int>(found.size());
    for (auto it = m_disabledReasons.begin(); it != m_disabledReasons.end();) {
        it = found.count(it->first) == 0 ? m_disabledReasons.erase(it) : std::next(it);
    }
    m_manifests = std::move(found);
    return count;
}

QList<ModManifest> ModHost::mods() const
{
    QList<ModManifest> result;
    for (const auto &[id, manifest] : m_manifests) {
        result.append(manifest);
    }
    return result;
}

std::optional<ModManifest> ModHost::manifest(const QString &modId) const
{
    const auto it = m_manifests.find(modId);
    if (it == m_manifests.end()) {
        return std::nullopt;
    }
    return it->second;
}

ModHost::LoadedMod *ModHost::loaded(const QString &modId) const
{
    const auto it = m_loaded.find(modId);
    return it == m_loaded.end() ? nullptr : it->second.get();
}

ModState ModHost::state(const QString &modId) const
{
    if (loaded(modId) != nullptr) {
        return ModState::Active;
    }
    return m_disabledReasons.count(modId) != 0 ? ModState::Disabled : ModState::Inactive;
}

QString ModHost::disabledReason(const QString &modId) const
{
    const auto it = m_disabledReasons.find(modId);
    return it == m_disabledReasons.end() ? QString() : it->second;
}

ModActivationRequest ModHost::activationRequest(const QString &modId) const
{
    ModActivationRequest request;
    const auto it = m_manifests.find(modId);
    if (it != m_manifests.end()) {
        request.modId = modId;
        request.name = it->second.name;
        request.description = it->second.description;
        request.permissions = it->second.permissions;
    }
    return request;
}

bool ModHost::activate(const QString &modId, bool permissionsAccepted)
{
    m_lastError.clear();
    const auto known = m_manifests.find(modId);
    if (known == m_manifests.end()) {
        m_lastError = tr("This mod is not installed.");
        return false;
    }
    if (loaded(modId) != nullptr) {
        return true;
    }
    if (!permissionsAccepted) {
        m_lastError = tr("The mod's permissions were not accepted.");
        return false;
    }
    const ModManifest manifest = known->second;

    QString error;
    const std::optional<QByteArray> source
        = readInside(manifest.directory, manifest.mainFile, kMaxScriptBytes, &error);
    if (!source) {
        disable(modId, error);
        m_lastError = error;
        return false;
    }

    auto mod = std::make_unique<LoadedMod>();
    LoadedMod *raw = mod.get();
    raw->manifest = manifest;

    ModApiHooks hooks;
    hooks.schema = [this] { return m_schemaProvider ? m_schemaProvider() : QVariant(); };
    hooks.results = [this] { return m_resultsProvider ? m_resultsProvider() : QVariant(); };
    hooks.userInvoked = [raw] { return raw->userInvoked; };
    // Signals reach the UI queued, so a slot cannot tear the mod down in the middle of its call.
    hooks.notify = [this, modId](const QString &text) {
        QMetaObject::invokeMethod(
            this, [this, modId, text] { emit notification(modId, text); }, Qt::QueuedConnection);
    };
    hooks.propose = [this, modId](const QString &sql) {
        QMetaObject::invokeMethod(
            this, [this, modId, sql] { emit queryProposed(modId, sql); }, Qt::QueuedConnection);
    };
    hooks.copyText = [this, modId](const QString &text) {
        QMetaObject::invokeMethod(
            this, [this, modId, text] { emit clipboardRequested(modId, text); },
            Qt::QueuedConnection);
    };
    hooks.log = [this, modId](const QString &level, const QString &text) {
        appendLog(modId,
                  level == QLatin1String("error")      ? ModLogLevel::Error
                      : level == QLatin1String("warn") ? ModLogLevel::Warn
                                                       : ModLogLevel::Info,
                  text);
    };
    hooks.registerCommand = [this, raw](const QString &id, const QString &title,
                                        const QJSValue &callback) {
        auto existing = std::find_if(raw->commands.begin(), raw->commands.end(),
                                     [&](const LoadedMod::Command &c) { return c.id == id; });
        if (existing != raw->commands.end()) {
            existing->title = title;
            existing->callback = callback;
        } else if (raw->commands.size() < kMaxCommandsPerMod) {
            raw->commands.append({ id, title, callback });
        } else {
            qjsEngine(raw->api.get())->throwError(QStringLiteral("Too many commands"));
            return;
        }
        QMetaObject::invokeMethod(this, [this] { emit commandsChanged(); }, Qt::QueuedConnection);
    };

    auto changed = [this] {
        QMetaObject::invokeMethod(this, [this] { emit extensionsChanged(); }, Qt::QueuedConnection);
    };
    // Same id again replaces the earlier entry; a mod can only hold so many of each kind.
    auto upsert = [raw](auto &list, const QString &id, auto &&entry, auto idOf) {
        auto existing = std::find_if(list.begin(), list.end(),
                                     [&](const auto &item) { return idOf(item) == id; });
        if (existing != list.end()) {
            *existing = std::forward<decltype(entry)>(entry);
            return true;
        }
        if (list.size() >= kMaxCommandsPerMod) {
            qjsEngine(raw->api.get())->throwError(QStringLiteral("Too many extensions"));
            return false;
        }
        list.append(std::forward<decltype(entry)>(entry));
        return true;
    };
    hooks.registerPanel = [raw, modId, upsert, changed](const QString &id, const QString &title,
                                                        const QString &qml) {
        if (upsert(raw->panels, id, ModPanel { modId, id, title, qml },
                   [](const ModPanel &p) { return p.id; })) {
            changed();
        }
    };
    hooks.registerContextAction
        = [raw, modId, upsert, changed](const QString &id, const QString &title,
                                        const QString &target, const QJSValue &callback) {
              if (upsert(raw->contextActions, id, ModContextAction { modId, id, title, target },
                         [](const ModContextAction &a) { return a.id; })) {
                  upsert(raw->contextCallbacks, id, LoadedMod::Command { id, {}, callback },
                         [](const LoadedMod::Command &c) { return c.id; });
                  changed();
              }
          };
    hooks.registerTheme = [raw, modId, upsert, changed](const QString &id, const QString &name,
                                                        const QVariantMap &tokens) {
        if (upsert(raw->themes, id, ModTheme { modId, id, name, tokens },
                   [](const ModTheme &t) { return t.id; })) {
            changed();
        }
    };
    hooks.hasCommand = [raw](const QString &commandId) {
        return std::any_of(raw->commands.begin(), raw->commands.end(),
                           [&](const LoadedMod::Command &c) { return c.id == commandId; });
    };
    hooks.registerShortcut
        = [raw, modId, upsert, changed](const QString &commandId, const QString &sequence) {
              if (upsert(raw->shortcuts, commandId, ModShortcut { modId, commandId, sequence },
                         [](const ModShortcut &s) { return s.commandId; })) {
                  changed();
              }
          };

    raw->engine = std::make_unique<QJSEngine>();
    raw->api = std::make_unique<ModApi>(manifest.permissions, std::move(hooks));
    QJSEngine::setObjectOwnership(raw->api.get(), QJSEngine::CppOwnership);
    const QJSValue factory
        = raw->engine->evaluate(QString::fromLatin1(kWrapperSource).arg(kModApiVersion));
    const QJSValue wrapper = factory.call({ raw->engine->newQObject(raw->api.get()) });
    raw->engine->globalObject().setProperty(QStringLiteral("quarry"),
                                            wrapper.property(QStringLiteral("quarry")));
    raw->engine->globalObject().setProperty(QStringLiteral("console"),
                                            wrapper.property(QStringLiteral("console")));

    m_loaded.emplace(modId, std::move(mod));
    m_disabledReasons.erase(modId);

    QJSValue result;
    bool timedOut = false;
    {
        Watchdog watchdog(raw->engine.get(), m_limit);
        result = raw->engine->evaluate(QString::fromUtf8(*source),
                                       QDir(manifest.directory).filePath(manifest.mainFile));
        timedOut = watchdog.fired();
    }
    if (timedOut || result.isError()) {
        const QString reason = timedOut ? tr("The mod ran for too long and was stopped.")
                                        : tr("The mod failed: %1").arg(describeError(result));
        disable(modId, reason);
        m_lastError = reason;
        return false;
    }
    emit stateChanged(modId);
    emit commandsChanged();
    return true;
}

void ModHost::release(const QString &modId)
{
    const auto it = m_loaded.find(modId);
    if (it != m_loaded.end()) {
        m_loaded.erase(it);
    }
}

void ModHost::deactivate(const QString &modId)
{
    if (loaded(modId) == nullptr) {
        return;
    }
    release(modId);
    emit stateChanged(modId);
    emit commandsChanged();
    emit extensionsChanged();
}

void ModHost::disable(const QString &modId, const QString &reason)
{
    release(modId);
    m_disabledReasons[modId] = reason;
    appendLog(modId, ModLogLevel::Error, reason);
    emit modDisabled(modId, reason);
    emit stateChanged(modId);
    emit commandsChanged();
    emit extensionsChanged();
}

QList<ModCommand> ModHost::commands() const
{
    QList<ModCommand> result;
    for (const auto &[id, mod] : m_loaded) {
        for (const LoadedMod::Command &command : mod->commands) {
            result.append({ id, command.id, command.title });
        }
    }
    return result;
}

bool ModHost::invokeCommand(const QString &modId, const QString &commandId)
{
    m_lastError.clear();
    LoadedMod *mod = loaded(modId);
    if (mod == nullptr) {
        m_lastError = tr("This mod is not active.");
        return false;
    }
    const auto it = std::find_if(mod->commands.begin(), mod->commands.end(),
                                 [&](const LoadedMod::Command &c) { return c.id == commandId; });
    if (it == mod->commands.end()) {
        m_lastError = tr("The mod has no such command.");
        return false;
    }
    return runUserCallback(modId, mod, it->callback);
}

QList<ModPanel> ModHost::panels() const
{
    QList<ModPanel> result;
    for (const auto &[id, mod] : m_loaded) {
        result.append(mod->panels);
    }
    return result;
}

QUrl ModHost::panelSource(const QString &modId, const QString &panelId) const
{
    const LoadedMod *mod = loaded(modId);
    if (mod == nullptr) {
        return {};
    }
    const auto it = std::find_if(mod->panels.begin(), mod->panels.end(),
                                 [&](const ModPanel &p) { return p.id == panelId; });
    if (it == mod->panels.end()) {
        return {};
    }
    // Same containment rule as the main file: the canonical path must stay in the mod's folder.
    const QFileInfo info(QDir(mod->manifest.directory).filePath(it->qmlFile));
    const QString canonicalDir = QDir(mod->manifest.directory).canonicalPath();
    const QString canonicalFile = info.canonicalFilePath();
    if (canonicalFile.isEmpty() || !info.isFile()
        || !canonicalFile.startsWith(canonicalDir + QLatin1Char('/'))) {
        return {};
    }
    return QUrl::fromLocalFile(canonicalFile);
}

QList<ModContextAction> ModHost::contextActions(const QString &target) const
{
    QList<ModContextAction> result;
    for (const auto &[id, mod] : m_loaded) {
        for (const ModContextAction &action : mod->contextActions) {
            if (target.isEmpty() || action.target == target) {
                result.append(action);
            }
        }
    }
    return result;
}

bool ModHost::invokeContextAction(const QString &modId, const QString &actionId)
{
    m_lastError.clear();
    LoadedMod *mod = loaded(modId);
    if (mod == nullptr) {
        m_lastError = tr("This mod is not active.");
        return false;
    }
    const auto it = std::find_if(mod->contextCallbacks.begin(), mod->contextCallbacks.end(),
                                 [&](const LoadedMod::Command &c) { return c.id == actionId; });
    if (it == mod->contextCallbacks.end()) {
        m_lastError = tr("The mod has no such action.");
        return false;
    }
    return runUserCallback(modId, mod, it->callback);
}

QList<ModTheme> ModHost::themes() const
{
    QList<ModTheme> result;
    for (const auto &[id, mod] : m_loaded) {
        result.append(mod->themes);
    }
    return result;
}

QList<ModShortcut> ModHost::shortcuts() const
{
    QList<ModShortcut> result;
    for (const auto &[id, mod] : m_loaded) {
        result.append(mod->shortcuts);
    }
    return result;
}

void ModHost::appendLog(const QString &modId, ModLogLevel level, const QString &text)
{
    ModLogEntry entry { modId, level, text, QDateTime::currentMSecsSinceEpoch() };
    std::deque<ModLogEntry> &lines = m_logs[modId];
    lines.push_back(entry);
    while (lines.size() > static_cast<std::size_t>(kMaxLogEntriesPerMod)) {
        lines.pop_front();
    }
    // Queued like the other mod signals: a slot must not run in the middle of the mod's call.
    QMetaObject::invokeMethod(
        this, [this, modId, entry] { emit logged(modId, entry); }, Qt::QueuedConnection);
}

QList<ModLogEntry> ModHost::logs(const QString &modId) const
{
    QList<ModLogEntry> result;
    for (const auto &[id, lines] : m_logs) {
        if (modId.isEmpty() || id == modId) {
            result.append(QList<ModLogEntry>(lines.begin(), lines.end()));
        }
    }
    if (modId.isEmpty()) {
        std::stable_sort(result.begin(), result.end(),
                         [](const ModLogEntry &a, const ModLogEntry &b) {
                             return a.timestampMs < b.timestampMs;
                         });
    }
    return result;
}

void ModHost::clearLogs(const QString &modId)
{
    if (modId.isEmpty()) {
        m_logs.clear();
    } else {
        m_logs.erase(modId);
    }
    emit logsCleared(modId);
}

bool ModHost::runUserCallback(const QString &modId, LoadedMod *mod, const QJSValue &callback)
{
    QJSValue result;
    bool timedOut = false;
    mod->userInvoked = true;
    {
        Watchdog watchdog(mod->engine.get(), m_limit);
        result = callback.call();
        timedOut = watchdog.fired();
    }
    mod->userInvoked = false;
    if (timedOut || result.isError()) {
        const QString reason = timedOut ? tr("The mod ran for too long and was stopped.")
                                        : tr("The mod failed: %1").arg(describeError(result));
        disable(modId, reason);
        m_lastError = reason;
        return false;
    }
    return true;
}

} // namespace quarry::mods
