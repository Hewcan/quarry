#pragma once

#include "quarry/mods/mod_manifest.h"

#include <QJSValue>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QVariant>
#include <QVariantMap>

#include <chrono>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <optional>

namespace quarry::mods {

enum class ModState {
    Inactive, // known from its manifest; no engine, no code loaded
    Active,
    Disabled, // failed or timed out; stays off until the user activates it again
};

struct ModCommand
{
    QString modId;
    QString id;
    QString title;
};

struct ModPanel
{
    QString modId;
    QString id;
    QString title;
    QString qmlFile; // relative to the mod's folder; resolved by `ModHost::panelSource`
};

struct ModContextAction
{
    QString modId;
    QString id;
    QString title;
    QString target; // "schema", "editor" or "results"
};

struct ModTheme
{
    QString modId;
    QString id;
    QString name;
    QVariantMap tokens; // token name -> "#rrggbb"; the app maps them onto its own Theme
};

struct ModShortcut
{
    QString modId;
    QString commandId;
    QString sequence; // "Mod+Shift+K"; the app decides about conflicts
};

enum class ModLogLevel {
    Info,
    Warn,
    Error,
};

// One line of a mod's log: what the mod wrote with `quarry.log` / `console.*`, plus the host's own
// notes about it (failures, timeouts).
struct ModLogEntry
{
    QString modId;
    ModLogLevel level = ModLogLevel::Info;
    QString text;
    qint64 timestampMs = 0; // msecs since the epoch
};

// What the UI shows before the user lets a mod run.
struct ModActivationRequest
{
    QString modId;
    QString name;
    QString description;
    QList<ModPermission> permissions;
};

// Runs JavaScript mods, each in its own QJSEngine (ARCHITECTURE §6.15).
//   - Lives in the UI thread. Mods load on demand: `discover` only reads manifests.
//   - No timers and no threads at rest; a watchdog thread lives only during one script call.
//   - A mod that throws or runs past the time limit is disabled alone; the rest keep working.
//   - Mods see no data without a granted permission, and nothing here can run a query: `propose`
//     only emits `queryProposed` for the user to review.
// This library links only Qt6::Core and Qt6::Qml: it has no access to sessions or result types.
class ModHost : public QObject
{
    Q_OBJECT
public:
    explicit ModHost(QObject *parent = nullptr);
    ~ModHost() override;

    // Per script call (activation or one command). Default 2 s.
    void setTimeLimit(std::chrono::milliseconds limit);
    [[nodiscard]] std::chrono::milliseconds timeLimit() const { return m_limit; }

    // Snapshots lent to mods holding schema.read / results.read. They are called on demand.
    void setSchemaProvider(std::function<QVariant()> provider);
    void setResultsProvider(std::function<QVariant()> provider);

    // Reads `<root>/<folder>/mod.json` for every folder; returns how many mods are valid.
    // Invalid ones are listed in `problems()`. Rescanning keeps active mods running.
    int discover(const QString &root);
    [[nodiscard]] QStringList problems() const { return m_problems; }

    [[nodiscard]] QList<ModManifest> mods() const;
    [[nodiscard]] std::optional<ModManifest> manifest(const QString &modId) const;
    [[nodiscard]] ModState state(const QString &modId) const;
    [[nodiscard]] QString disabledReason(const QString &modId) const;
    [[nodiscard]] ModActivationRequest activationRequest(const QString &modId) const;

    // Loads and runs the mod's main file. `permissionsAccepted` must be true: it is the user's
    // answer to `activationRequest`. Returns false (and `lastError()` says why) when the mod
    // is unknown, the user did not accept, or the script failed (the mod is then Disabled).
    bool activate(const QString &modId, bool permissionsAccepted);
    void deactivate(const QString &modId);
    [[nodiscard]] QString lastError() const { return m_lastError; }

    [[nodiscard]] QList<ModCommand> commands() const;
    // The only way a mod's command runs: called because a human chose it.
    bool invokeCommand(const QString &modId, const QString &commandId);

    // Extension points (docs/MODS.md). Only active mods contribute.
    [[nodiscard]] QList<ModPanel> panels() const;
    // Absolute file URL of a panel's QML, or an empty URL when the mod is not active, has no such
    // panel or the file is missing or outside the mod's folder. The app loads it on demand.
    [[nodiscard]] QUrl panelSource(const QString &modId, const QString &panelId) const;
    [[nodiscard]] QList<ModContextAction> contextActions(const QString &target = {}) const;
    bool invokeContextAction(const QString &modId, const QString &actionId);
    [[nodiscard]] QList<ModTheme> themes() const;
    [[nodiscard]] QList<ModShortcut> shortcuts() const;

    // The mod's log, oldest first, at most `kMaxLogEntriesPerMod` lines. It outlives deactivation
    // and failure so the user can read why a mod stopped; `discover` drops it for mods that are
    // gone. An empty `modId` returns every mod's lines in time order.
    static constexpr int kMaxLogEntriesPerMod = 500;
    [[nodiscard]] QList<ModLogEntry> logs(const QString &modId = {}) const;
    void clearLogs(const QString &modId = {});

signals:
    void stateChanged(const QString &modId);
    void commandsChanged();
    // Panels, context actions, themes or shortcuts changed.
    void extensionsChanged();
    void modDisabled(const QString &modId, const QString &reason);
    void notification(const QString &modId, const QString &text);
    // SQL a mod suggests. The receiver puts it in the editor; it is never executed from here.
    void queryProposed(const QString &modId, const QString &sql);
    // Text a mod wants on the clipboard (needs clipboard.write, only during a user command).
    void clipboardRequested(const QString &modId, const QString &text);
    // A line was added to a mod's log (also emitted for `logs()` entries the host wrote itself).
    void logged(const QString &modId, const quarry::mods::ModLogEntry &entry);
    void logsCleared(const QString &modId);

private:
    void appendLog(const QString &modId, ModLogLevel level, const QString &text);

    struct LoadedMod;

    LoadedMod *loaded(const QString &modId) const;
    // Runs a callback a human chose, under the time limit; disables the mod if it fails.
    bool runUserCallback(const QString &modId, LoadedMod *mod, const QJSValue &callback);
    void disable(const QString &modId, const QString &reason);
    void release(const QString &modId);

    std::map<QString, ModManifest> m_manifests;
    std::map<QString, std::unique_ptr<LoadedMod>> m_loaded;
    std::map<QString, QString> m_disabledReasons;
    std::map<QString, std::deque<ModLogEntry>> m_logs;
    QStringList m_problems;
    QString m_lastError;
    std::chrono::milliseconds m_limit { 2000 };
    std::function<QVariant()> m_schemaProvider;
    std::function<QVariant()> m_resultsProvider;
};

} // namespace quarry::mods
