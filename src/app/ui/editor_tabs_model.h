#pragma once

#include <quarry/editor_tab.h>
#include <quarry/editor_tab_store.h>
#include <quarry/object_path.h>

#include <QAbstractListModel>
#include <QString>
#include <QThreadPool>
#include <QTimer>
#include <QUrl>
#include <QUuid>
#include <QVariantList>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

#include <optional>
#include <vector>

namespace quarry {
class ISqlDialect;
}

namespace quarry::ui {

class ConnectionController;

// The open SQL editor tabs (ARCHITECTURE section 11.2): the list for the tab bar, the text of
// each tab kept in memory and saved to quarry.db through EditorTabStore, and the statement
// logic of the editor (current statement, what Mod+Enter would run) computed with the
// dialect's splitStatements().
//
// Data tabs (H2) are rows of the same list: a table opened from the tree. Only the reference to
// the object is stored (connection, path, kind), never rows, filters or pending changes. After a
// restart the tab is back, and its rows are read when it becomes the current tab (dataRequested),
// so starting does not connect to every database that had a tab open.
//
// Structure tabs (H11 phase 4) are rows of the list too: the columns, indexes, foreign keys and
// reconstructed DDL of one table, view or materialized view of a connection, read-only. Stored as
// a reference like the data tabs, one per object and connection, closed without asking.
//
// Migration tabs (H12 phase B) are rows of the list too: the code of one migration file, read-only,
// opened from the Migrations folder of the tree. They are not stored.
//
// The tab that was current is stored too (EditorTabStore::setCurrent) and is current again.
//
// Saving: an edit schedules a save `saveDelay` ms after the last one; creating a tab, closing
// it, changing its connection and destroying the model write at once. Nothing is written
// before start() has loaded the stored tabs, except a tab the user opens meanwhile.
class EditorTabsModel : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(
        QString databasePath READ databasePath WRITE setDatabasePath NOTIFY configChanged FINAL)
    // Gives the connection list (name, color, production) and the engines (dialect).
    Q_PROPERTY(quarry::ui::ConnectionController *connections READ connections WRITE setConnections
                   NOTIFY configChanged FINAL)
    Q_PROPERTY(int count READ count NOTIFY countChanged FINAL)
    Q_PROPERTY(
        int currentIndex READ currentIndex WRITE setCurrentIndex NOTIFY currentIndexChanged FINAL)
    Q_PROPERTY(bool loaded READ loaded NOTIFY loadedChanged FINAL)
    Q_PROPERTY(int saveDelay READ saveDelay WRITE setSaveDelay NOTIFY configChanged FINAL)
    Q_PROPERTY(int splitDelay READ splitDelay WRITE setSplitDelay NOTIFY configChanged FINAL)

public:
    enum Role {
        IdRole = Qt::UserRole + 1,
        TitleRole,
        ConnectionIdRole, // "" = none
        DatabaseRole, // query tabs: "" = the connection's own
        ConnectionNameRole,
        ColorIndexRole, // -1 = none
        ProductionRole,
        DefinitionRole, // KSyntaxHighlighting definition of the tab's dialect (loads the engine)
        TabKindRole, // "query" | "data" | "structure" | "migration"
        DisplayTitleRole, // what the tab shows: the title, or a migration's name without its date
        ModifiedRole, // a query tab with a file or saved query behind it and changes not in it
    };

    static constexpr int kDefaultSaveDelayMs = 1000;
    static constexpr int kDefaultSplitDelayMs = 250;

    explicit EditorTabsModel(QObject *parent = nullptr);
    // Writes what is pending; the store's destructor then finishes the queued writes.
    ~EditorTabsModel() override;

    QString databasePath() const { return m_databasePath; }
    void setDatabasePath(const QString &path);
    ConnectionController *connections() const { return m_connections; }
    void setConnections(ConnectionController *connections);
    int count() const { return static_cast<int>(m_tabs.size()); }
    int currentIndex() const { return m_current; }
    void setCurrentIndex(int index);
    bool loaded() const { return m_loaded; }
    int saveDelay() const { return m_saveTimer.interval(); }
    void setSaveDelay(int ms) { m_saveTimer.setInterval(ms); }
    int splitDelay() const { return m_splitTimer.interval(); }
    void setSplitDelay(int ms) { m_splitTimer.setInterval(ms); }

    // Starts loading the stored tabs (creates the store and its thread). Idempotent. The app
    // calls it after the first frame.
    Q_INVOKABLE void start();

    // Opens a tab, makes it current and stores it. It gets the connection of the current tree
    // node (`treeConnectionId`, "" = none), else the one of the current tab, else none. Returns
    // its row.
    Q_INVOKABLE int openTab(const QString &treeConnectionId);
    // The same with `text` already in it (a query a mod proposed). Nothing runs.
    Q_INVOKABLE int openTabWithText(const QString &treeConnectionId, const QString &text);
    // Opens one query tab per file, with its text and its name as the title. A copy: nothing is
    // ever written back. The files are read on a pool thread; one that cannot be read or is over
    // kMaxSqlFileBytes is reported with failed(). Waits for the stored tabs to load.
    Q_INVOKABLE void openSqlFiles(const QString &treeConnectionId, const QList<QUrl> &files);
    static constexpr qint64 kMaxSqlFileBytes = 10LL * 1024 * 1024;

    // Opens (or shows, when it is open already) the data tab of a table, view or materialized view
    // of a connection, and asks for its rows with dataRequested(). `kind` is the tree's kind name
    // ("table", "view", "materializedView"). Returns its row, -1 when the arguments make no sense.
    Q_INVOKABLE int openData(const QString &connectionId, const QStringList &parts,
                             const QString &kind);
    Q_INVOKABLE bool isData(int row) const;
    // The row of the data tab of that object and connection, -1 when it is not open.
    Q_INVOKABLE int dataRowOf(const QString &connectionId, const QStringList &parts,
                              const QString &kind) const;
    // Opens (or shows, when it is open already) the structure tab of a table, view or materialized
    // view. `kind` as in openData(), or "sequence", "function", "procedure" or "trigger" for a tab
    // with only its DDL. Returns its row, -1 when the arguments make no sense. It reads nothing by
    // itself: StructureController does when the tab is shown.
    Q_INVOKABLE int openStructure(const QString &connectionId, const QStringList &parts,
                                  const QString &kind);
    Q_INVOKABLE bool isStructure(int row) const;
    // The object of a structure tab ({} for any other).
    std::optional<quarry::ObjectPath> structureOf(int row) const;
    // Opens (or shows) the ER diagram tab (H29) of the tables under `scopeParts` (a database or a
    // schema of the tree: [db] or [db, schema]). Returns its row, -1 when the arguments make no
    // sense. It reads nothing by itself: ErDiagramController does when the tab is shown.
    Q_INVOKABLE int openDiagram(const QString &connectionId, const QStringList &scopeParts);
    Q_INVOKABLE bool isDiagram(int row) const;
    // The scope of an ER diagram tab ({} for any other).
    std::optional<quarry::ObjectPath> diagramOf(int row) const;
    // The parts and the kind name (as in openData() and openStructure()) of the object of a data or
    // structure tab, for QML ({} / "" for any other tab).
    Q_INVOKABLE QStringList objectPartsOf(int row) const;
    Q_INVOKABLE QString objectKindOf(int row) const;
    // Opens (or shows, when it is open already) the tab of migration `name` of a database of a
    // connection (`database`: the migration settings' key, "" = the connection's own). The title is
    // the name. Returns its row, -1 when the arguments make no sense.
    Q_INVOKABLE int openMigration(const QString &connectionId, const QString &database,
                                  const QString &name);
    Q_INVOKABLE bool isMigration(int row) const;
    // The migration of a migration tab ("" for any other).
    Q_INVOKABLE QString migrationOf(int row) const;
    // The settings database of a migration tab ("" for the connection's own, and for other tabs).
    Q_INVOKABLE QString migrationDatabaseOf(int row) const;
    // The table of a data tab ({} for a query tab).
    std::optional<quarry::ObjectPath> tableOf(int row) const;
    Q_INVOKABLE void closeTab(int row); // deletes its stored text
    Q_INVOKABLE bool hasText(int row) const;
    Q_INVOKABLE void cycle(int step); // next (+1) / previous (-1), wrapping

    Q_INVOKABLE QString idOf(int row) const;
    // The tabs on screen besides the current one (split view): their pending rows are asked for
    // too.
    Q_INVOKABLE void setShownTabs(const QStringList &tabIds);
    Q_INVOKABLE QString titleOf(int row) const;
    Q_INVOKABLE QString connectionIdOf(int row) const;
    Q_INVOKABLE QString textOf(int row) const;
    Q_INVOKABLE int cursorOf(int row) const;
    Q_INVOKABLE void setText(int row, const QString &text);
    Q_INVOKABLE void setCursor(int row, int position);
    // "" = none. Stored at once.
    Q_INVOKABLE void setConnection(int row, const QString &connectionId);
    // The database a query tab runs against ("" = the connection's own). Another connection
    // resets it.
    Q_INVOKABLE QString databaseOf(int row) const;
    Q_INVOKABLE void setDatabase(int row, const QString &database);
    // KSyntaxHighlighting definition of the tab's dialect; "SQL" without a connection. Loads the
    // engine's plugin the first time (UI thread, a few ms).
    Q_INVOKABLE QString definitionOf(int row) const;

    // Statement under `position` using the last split: {index (-1 = none), count, begin, end
    // (UTF-16 offsets, end exclusive), startLine, endLine (1-based)}. Between statements it is
    // the previous one, or the first when there is none before.
    Q_INVOKABLE QVariantMap statementAt(int row, int position);
    // The same, splitting the text again first when it was edited since the last split (the
    // debounce has not fired yet): autocompletion must see what was just typed.
    Q_INVOKABLE QVariantMap statementNow(int row, int position);
    // What Mod+Enter (all = false, the statement at `position`) and Mod+Shift+Enter (all = true)
    // would run: {ok, kind ("statement" | "all" | "none"), message (for the screen reader),
    // tabId, connectionId, index, count, ranges: [{begin, end, startLine, endLine}]}. Splits
    // fresh text, ignoring the debounce. With ok, runRequested() is emitted with the same map:
    // the hook H1.6 uses to execute those ranges.
    // `append`: the results go in new result tabs, beside those of the previous run.
    Q_INVOKABLE QVariantMap run(int row, bool all, int position, bool append = false);
    // Mod+Shift+Enter with a selection [begin, end): only the statements it touches run (kind
    // "selection"). An empty selection is the same as run(row, true, position).
    Q_INVOKABLE QVariantMap runSelection(int row, int position, int begin, int end);

    // Writes every tab with pending changes now.
    Q_INVOKABLE void flush();

    // Moves a tab to another place of the bar; the order is stored.
    Q_INVOKABLE void moveTab(int from, int to);
    // Query tabs only; an empty name is ignored. The file or saved query keeps its own name.
    Q_INVOKABLE void renameTab(int row, const QString &title);
    Q_INVOKABLE bool isQuery(int row) const;
    Q_INVOKABLE bool isModified(int row) const;
    // Writes a query tab where it came from. "file": writing on a pool thread (fileSaved(),
    // saveConflict() or failed() follow); "library": savedQuerySaveRequested() was emitted;
    // "needsPath": it has neither, ask for a file and call saveTabAs(); "none": not a query tab.
    // Without `overwrite` a file that changed on disk since it was read is left alone.
    Q_INVOKABLE QString saveTab(int row, bool overwrite = false);
    Q_INVOKABLE void saveTabAs(int row, const QUrl &file);
    // The tab holds a saved query: Save writes back to it.
    Q_INVOKABLE void linkSavedQuery(int row, const QString &savedQueryId);
    // The saved query of that tab is gone: the next Save asks for a file.
    Q_INVOKABLE void unlinkSavedQuery(const QString &tabId);

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

signals:
    void configChanged();
    void countChanged();
    void currentIndexChanged();
    void loadedChanged();
    // The statements of a tab were split again (after an edit, or a connection change).
    void statementsChanged(int row);
    void runRequested(const QVariantMap &plan);
    // A data tab was opened: QueryController reads its rows.
    void dataRequested(const QString &tabId);
    void fileSaved(const QString &fileName);
    // The file changed on disk since it was read: saveTab(row, true) overwrites it.
    void saveConflict(const QString &tabId, const QString &fileName);
    void savedQuerySaveRequested(const QString &tabId, const QString &savedQueryId,
                                 const QString &sql);
    // A store operation failed (message in plain language, technical detail apart).
    void failed(const QString &message, const QString &detail);

private:
    QVariantMap plan(int row, bool all, int position, int selectionBegin, int selectionEnd,
                     bool append = false);
    struct Statement
    {
        qsizetype begin = 0;
        qsizetype end = 0;
        int startLine = 1;
        int endLine = 1;
    };
    struct Tab
    {
        quarry::EditorTab data;
        bool dirty = false;
        std::optional<quarry::ObjectPath> table; // set for data tabs, which are never stored
        std::optional<quarry::ObjectPath> structure; // set for structure tabs, never stored either
        std::optional<quarry::ObjectPath> diagram; // set for ER diagram tabs (the scope)
        QString migration; // set for migration tabs, which are never stored either
        QString migrationDatabase; // migration tabs: the settings' database key
        bool stored() const { return migration.isEmpty(); }
        bool dataPending = false; // restored data tab whose rows have not been requested yet
        bool computed = false; // statements holds a split (possibly of older text)
        bool stale = false; // edited since that split
        std::vector<Statement> statements;
    };

    bool valid(int row) const { return row >= 0 && row < count(); }
    void ensureStore();
    void saveNow(int row);
    int rowOfId(const QString &tabId) const;
    void writeFile(int row, const QString &path, bool checkDisk);
    // Remembers what is now in the tab's file or saved query.
    void markSaved(int row, const QString &text);
    void markDirty(int row);
    void renumber();
    void onLoaded(const QList<quarry::EditorTab> &tabs);
    void onStoreFailed(const quarry::Error &error);
    void onConnectionRemoved(const QString &id);
    void connectionsRefreshed();
    // Asks for the rows of the current data tab if it was restored and is waiting for them.
    void requestPendingData();
    void requestPendingData(int row);
    QStringList m_shownTabs;
    void storeCurrent();
    QString nextTitle() const;
    int addQueryTab(const QString &treeConnectionId, const QString &text, const QString &title);
    QString uniqueTitle(const QString &name) const;
    const quarry::ISqlDialect *dialectOf(const Tab &tab, QString *error = nullptr) const;
    void split(Tab &tab);
    QVariantMap rangeMap(const Statement &s) const;

    QString m_databasePath;
    ConnectionController *m_connections = nullptr; // cleared by its destroyed() signal
    quarry::EditorTabStore *m_store = nullptr;
    std::vector<Tab> m_tabs;
    int m_current = -1;
    // openSqlFiles() before the stored tabs were loaded.
    QList<QUrl> m_pendingFiles;
    QString m_pendingFilesConnection;
    bool m_started = false;
    bool m_loaded = false;
    QTimer m_saveTimer;
    QTimer m_splitTimer;
    mutable QHash<QString, QString> m_definitions; // engine id -> definition name
    // One thread, so two saves of a file land in order. Its destructor waits for them.
    QThreadPool m_writer;
};

} // namespace quarry::ui
