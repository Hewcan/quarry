#pragma once

#include "command.h"
#include "command_registry.h"
#include "completion_controller.h"
#include "editor_tabs_model.h"
#include "mod_list_model.h"
#include "mod_log_model.h"
#include "query_controller.h"
#include "theme_manager.h"

#include <quarry/mods/mod_host.h>

#include <QHash>
#include <QMap>
#include <QObject>
#include <QPointer>
#include <QStringList>
#include <QThreadPool>
#include <QTimer>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

#include <functional>

namespace quarry::ui {

// The JavaScript mods in the app (ARCHITECTURE section 6.15, docs/MODS.md). It owns the ModHost and
// connects it to the rest of the window: the commands of the active mods and their themes in the
// command palette, what a mod proposes (a new editor tab, never run), copies (the clipboard) or
// says (a notice and an announcement), and the schema and results it may read.
//
// Nothing here runs before the first frame: start() is called after it. No mod starts by itself;
// activate() asks for the mod's permissions first unless the user accepted exactly the same ones
// before (`<config>/mods.json`).
class ModController : public QObject
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(quarry::ui::EditorTabsModel *tabs READ tabs WRITE setTabs NOTIFY tabsChanged FINAL)
    Q_PROPERTY(quarry::ui::QueryController *queries READ queries WRITE setQueries NOTIFY
                   queriesChanged FINAL)
    Q_PROPERTY(quarry::ui::CompletionController *completion READ completion WRITE setCompletion
                   NOTIFY completionChanged FINAL)
    // Where mods.json, AGENTS.md and mods/ live; empty = $QUARRY_CONFIG_DIR or ~/.config/quarry.
    // Set it before start().
    Q_PROPERTY(QString configDirectory READ configDirectory WRITE setConfigDirectory NOTIFY
                   configChanged FINAL)
    Q_PROPERTY(quarry::ui::ModListModel *mods READ mods CONSTANT FINAL)
    Q_PROPERTY(quarry::ui::ModLogModel *log READ log CONSTANT FINAL)
    // "<folder>: <reason>" for each folder of the mods directory that is not a valid mod.
    Q_PROPERTY(QStringList problems READ problems NOTIFY problemsChanged FINAL)
    Q_PROPERTY(bool started READ started NOTIFY startedChanged FINAL)
    // The folder that holds the mods, for the "no mods" text.
    Q_PROPERTY(QString modsDirectory READ modsRoot NOTIFY startedChanged FINAL)
    // The last thing a mod said or the app did about one, for the status bar; empty after a while.
    Q_PROPERTY(QString notice READ notice NOTIFY noticeChanged FINAL)

public:
    // Longest text of a cell given to a mod; a longer one is cut with an ellipsis.
    static constexpr int kMaxCellChars = 4096;
    static constexpr int kMaxResultRows = 1000;
    static constexpr int kNoticeMs = 10000;

    explicit ModController(QObject *parent = nullptr);
    // Finishes the file writes in flight.
    ~ModController() override;

    EditorTabsModel *tabs() const { return m_tabs; }
    void setTabs(EditorTabsModel *tabs);
    QueryController *queries() const { return m_queries; }
    void setQueries(QueryController *queries);
    CompletionController *completion() const { return m_completion; }
    void setCompletion(CompletionController *completion);
    QString configDirectory() const { return m_configDirectory; }
    void setConfigDirectory(const QString &dir);
    ModListModel *mods() { return m_list; }
    ModLogModel *log() { return m_log; }
    QStringList problems() const { return m_problems; }
    bool started() const { return m_started; }
    QString notice() const { return m_notice; }
    quarry::mods::ModHost *host() const { return m_host; }
    // The mods' settings file (`<config>/mods.json`) and the mods folder, as start() resolves them.
    QString permissionsFile() const;
    QString modsRoot() const;
    // True once the permissions file has been read (off the UI thread) and AGENTS.md written.
    bool ready() const { return m_ready; }

    // The command registry that gets the mods' commands and the theme the mods' themes go to. Not
    // owned; both outlive the window.
    Q_INVOKABLE void attach(quarry::ui::CommandRegistry *commands, quarry::ui::ThemeManager *theme);
    // Reads the manifests and, off the UI thread, writes AGENTS.md and reads mods.json. Idempotent.
    // Called after the first frame.
    Q_INVOKABLE void start();
    // Looks at the mods folder again.
    Q_INVOKABLE void rescan();

    // Asks for the mod's permissions (permissionRequested) unless the user accepted the same ones
    // before; then activates it. A disabled mod can be activated again.
    Q_INVOKABLE void activate(const QString &modId);
    // The answer "Allow and activate": stores the permissions and activates.
    Q_INVOKABLE void confirmActivation(const QString &modId);
    Q_INVOKABLE void deactivate(const QString &modId);
    // "" = every mod's log.
    Q_INVOKABLE void clearLog(const QString &modId = {});
    // The lines the console shows, on the clipboard.
    Q_INVOKABLE void copyLog();
    Q_INVOKABLE void dismissNotice();
    // The permission ids the user accepted for the mod (sorted); empty = none or not read yet.
    Q_INVOKABLE QStringList acceptedPermissions(const QString &modId) const;

    // What `quarry.schema()` and `quarry.results()` hand to a mod (docs/AUTHORING.md section 6).
    QVariant schemaSnapshot() const;
    QVariant resultsSnapshot() const;

signals:
    void tabsChanged();
    void queriesChanged();
    void completionChanged();
    void configChanged();
    void problemsChanged();
    void startedChanged();
    void readyChanged();
    void noticeChanged();
    // The user has to accept these before the mod runs: {modId, name, version, description,
    // permissions: [{id, description, exposesData, warning}]}.
    void permissionRequested(const QVariantMap &request);
    // For the screen reader (and the window's announcement mechanism).
    void announcement(const QString &text, bool assertive);

private:
    struct Desired
    {
        QString title;
        QString category;
        std::function<void()> run;
    };

    void onCommandsChanged();
    void rebuildCommands();
    void onModDisabled(const QString &modId, const QString &reason);
    void onNotification(const QString &modId, const QString &text);
    void onQueryProposed(const QString &modId, const QString &sql);
    void onClipboardRequested(const QString &modId, const QString &text);
    void applyTheme(const QString &modId, const QString &themeId);
    void restoreDefaultTheme();
    void doActivate(const QString &modId);
    void say(const QString &text, bool assertive = false);
    void setNotice(const QString &text);
    void setProblems(const QStringList &problems);
    QVariantMap requestFor(const QString &modId) const;
    QStringList currentPermissionIds(const QString &modId) const;
    QString nameOf(const QString &modId) const;
    void writePermissions();

    QPointer<EditorTabsModel> m_tabs;
    QPointer<QueryController> m_queries;
    QPointer<CompletionController> m_completion;
    QPointer<CommandRegistry> m_registry;
    QPointer<ThemeManager> m_theme;
    quarry::mods::ModHost *m_host = nullptr;
    ModListModel *m_list = nullptr;
    ModLogModel *m_log = nullptr;
    QThreadPool m_io; // one thread: the writes of mods.json keep their order
    QString m_configDirectory;
    QString m_dir; // resolved by start()
    QStringList m_problems;
    bool m_started = false;
    bool m_ready = false;
    QString m_notice;
    QTimer m_noticeTimer;
    QHash<QString, QStringList> m_accepted; // mod id -> sorted permission ids
    QHash<QString, Command *> m_commands; // by command id
    QString m_themeKey; // "modId/themeId" of the theme on show, "" = the normal one
};

} // namespace quarry::ui
