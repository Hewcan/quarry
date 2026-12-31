pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import QtQml
import Quarry.Controls

// The application frame: toolbar, sidebar | (editor / results), status bar. Every action is a
// Command in CommandRegistry; the shortcuts, the menu and the palette all read that registry.
Item {
    id: shell

    // Regions in F6 order. Hidden ones are skipped.
    readonly property list<Item> regions: [mainLayout.sidebarRegion, mainLayout.editorRegion, mainLayout.resultsRegion, mainLayout.statusRegion]
    readonly property list<Command> ownCommands: commands.all
    readonly property alias commandSet: commands
    // Overlays are created on first use (and preloaded when idle) to keep them off the startup
    // path; each is null until then.
    readonly property Item overlayItem: T.Overlay.overlay
    readonly property var paletteDialog: overlays.paletteLoader.item
    readonly property var settingsDialog: overlays.settingsLoader.item
    readonly property var aboutDialog: overlays.aboutLoader.item
    readonly property var connectionDialog: overlays.connectionLoader.item
    readonly property var deleteDialog: overlays.deleteLoader.item
    readonly property var importDialog: overlays.importLoader.item
    readonly property var dataImportDialog: overlays.dataImportLoader.item
    readonly property var savePicker: overlays.savePickerLoader.item
    readonly property var saveConflictDialog: overlays.saveConflictLoader.item
    readonly property Item aiButton: mainLayout.aiButton
    readonly property var closeTabDialog: overlays.closeTabLoader.item
    readonly property var confirmRunDialog: overlays.confirmRunLoader.item
    readonly property var variablesDialog: overlays.variablesLoader.item
    readonly property var confirmAnalyzeDialog: overlays.confirmAnalyzeLoader.item
    readonly property var queryPasswordDialog: overlays.queryPasswordLoader.item
    readonly property var sshSecretDialog: overlays.sshSecretLoader.item
    readonly property var hostKeyDialog: overlays.hostKeyLoader.item
    readonly property var previewDialog: overlays.previewLoader.item
    readonly property var applyConfirmDialog: overlays.applyConfirmLoader.item
    readonly property var migrationConfirmDialog: overlays.migrationConfirmLoader.item
    readonly property var migrationSettingsDialog: overlays.migrationSettingsLoader.item
    readonly property var migrationRunningDialog: overlays.migrationRunningLoader.item
    readonly property var discardDialog: overlays.discardLoader.item
    readonly property var exportDialog: overlays.exportLoader.item
    readonly property alias exporter: exportCtl
    readonly property var tableEditorDialog: overlays.tableEditorLoader.item
    readonly property var dumpDialog: overlays.dumpLoader.item
    readonly property alias dumper: dumpCtl
    readonly property var sessionsDialog: overlays.sessionsLoader.item
    readonly property alias serverSessions: sessionsCtl
    readonly property var filePicker: overlays.pickerLoader.item
    readonly property alias connections: connectionsCtl
    readonly property alias sidebar: mainLayout.sidebar
    readonly property alias editorTabs: tabsModel
    readonly property alias historyModel: historyModel
    readonly property alias savedModel: savedModel
    // The History / Saved panel, under the schema tree: null until it is shown for the first time.
    readonly property var library: mainLayout.libraryLoader.item
    readonly property var historyOptOutDialog: overlays.historyOptOutLoader.item
    readonly property alias editorArea: mainLayout.editorArea
    readonly property alias queries: queryCtl
    readonly property alias migrations: migrationsCtl
    readonly property alias structure: structureCtl
    readonly property alias diagrams: diagramCtl
    readonly property alias ai: aiCtl
    readonly property alias completion: completionCtl
    readonly property alias mods: modsCtl
    readonly property var modConsoleDialog: overlays.modConsoleLoader.item
    readonly property var modPermissionDialog: overlays.modPermissionLoader.item
    readonly property alias resultsPanel: mainLayout.resultsPanel
    readonly property alias statusItem: mainLayout.statusItem
    readonly property alias menuBar: mainLayout.menuBar
    readonly property alias toolbarArea: mainLayout.toolbarArea
    readonly property alias commands: commands
    readonly property alias saveLayout: saveLayout
    readonly property var paletteLoader: overlays.paletteLoader
    readonly property var settingsLoader: overlays.settingsLoader
    readonly property var aboutLoader: overlays.aboutLoader
    readonly property var updateLoader: overlays.updateLoader
    readonly property var pickerLoader: overlays.pickerLoader
    readonly property var sqlPickerLoader: overlays.sqlPickerLoader
    readonly property var dataPickerLoader: overlays.dataPickerLoader
    readonly property var modConsoleLoader: overlays.modConsoleLoader
    // The connection chooser of the current editor tab, in the toolbar.
    readonly property alias connectionCombo: mainLayout.connectionCombo
    // Where the connections live; empty = the application's own. Tests use a temporary one.
    property string databasePath: ""
    property string providerDirectory: ""
    property bool sidebarVisible: shell.flag("sidebarVisible", true)
    // The panel of the current tab (QueryState.panelOpen): each tab starts with it closed and
    // opens it when a query ends or an error arrives. Not remembered between runs.
    property bool resultsVisible: false
    onResultsVisibleChanged: queryCtl.current.panelOpen = resultsVisible
    // Not remembered between runs: the panel starts closed so it adds nothing to the startup.
    property bool libraryVisible: false
    // Bumped when a connection changes, so the status bar re-reads "history off".
    property int connectionsRevision: 0
    readonly property bool tabHistoryOff: {
        shell.connectionsRevision;
        const id = mainLayout.editorArea.currentView?.connectionId ?? "";
        const row = id === "" ? -1 : connectionsCtl.model.indexOf(id);
        return row >= 0 && connectionsCtl.model.get(row).recordHistory === false;
    }
    // The current editor tab's engine can show a query plan (Capability::Explain).
    readonly property bool explainAvailable: {
        shell.connectionsRevision;
        const editor = mainLayout.editorArea.currentEditor;
        return editor !== null && editor.connectionId !== "" && queryCtl.supportsExplain(editor.connectionId);
    }
    readonly property string selectedSummary: mainLayout.sidebar.hasCurrent ? qsTr("Selected connection: %1").arg(mainLayout.sidebar.currentName) + (mainLayout.sidebar.currentProduction ? ", " + qsTr("production") : "") : ""
    readonly property string cursorSummary: mainLayout.editorArea.currentEditor ? qsTr("Ln %1, Col %2").arg(mainLayout.editorArea.currentEditor.line).arg(mainLayout.editorArea.currentEditor.column) : ""
    readonly property int defaultSidebarWidth: Theme.controlHeight * 10
    readonly property int defaultResultsHeight: Theme.controlHeight * 8

    // QSettings (INI) gives booleans back as strings.
    function flag(key, fallback) {
        const v = LayoutStore.value(key, fallback);
        return v === true || v === "true";
    }

    function showOverlay(loader) {
        loader.active = true;
        loader.item.open();
    }

    // A mod asks for permissions the user has not accepted yet (or that changed).
    function askModPermission(request) {
        overlays.modPermissionLoader.active = true;
        overlays.modPermissionLoader.item.openFor(request);
    }

    function openConnectionDialog(id, copied) {
        overlays.connectionLoader.active = true;
        overlays.connectionLoader.item.openFor(id, copied === true);
    }

    function importConnections() {
        overlays.importLoader.active = true;
        overlays.importLoader.item.openImport();
    }

    // CSV, TSV and XLSX files: the import dialog, preselecting the connection in use.
    function openDataFiles(urls) {
        overlays.dataImportLoader.active = true;
        const active = mainLayout.sidebar.hasCurrent ? mainLayout.sidebar.currentId : mainLayout.editorArea.currentView?.connectionId ?? "";
        overlays.dataImportLoader.item.openFiles(urls, active);
    }

    function askDelete(id) {
        const row = connectionsCtl.model.indexOf(id);
        if (row < 0)
            return;
        const c = connectionsCtl.model.get(row);
        overlays.deleteLoader.active = true;
        overlays.deleteLoader.item.openFor(id, c.name, c.production);
    }


    // ---- data tabs ---------------------------------------------------------------------------

    readonly property var currentEdits: queryCtl.current.edits
    readonly property bool dataEditable: mainLayout.editorArea.currentData !== null && currentEdits.editable && !currentEdits.saving && !currentEdits.reloading
    readonly property bool dataPending: mainLayout.editorArea.currentData !== null && currentEdits.pendingCount > 0 && !currentEdits.saving && !currentEdits.reloading
    // Set once the user agreed to lose the pending changes at quit.
    property bool quitConfirmed: false
    // Where the focus was when the panel opened: Esc brings it back there.
    property Item libraryReturn: null

    function openData(object) {
        if (!object || !object.openable)
            return;
        const row = tabsModel.openData(object.connectionId, object.parts, object.kind);
        if (row < 0)
            return;
        mainLayout.editorArea.errorMessage = "";
        mainLayout.editorArea.announce(qsTr("%1 opened, table data").arg(object.name));
        Qt.callLater(() => mainLayout.editorRegion.focusDefault());
    }

    // The name of the current tab, for the window title. titleOf() is a method, so the revision
    // is what tells the binding that a tab was renamed or moved.
    property int titleRevision: 0
    readonly property string activeTabTitle: {
        void titleRevision;
        void tabsModel.count;
        return tabsModel.currentIndex < 0 ? "" : tabsModel.titleOf(tabsModel.currentIndex);
    }

    Connections {
        target: tabsModel

        function onDataChanged() {
            shell.titleRevision++;
        }

        function onRowsMoved() {
            shell.titleRevision++;
        }
    }

    // Fresh sessions for a connection: the one of the tree and the idle ones of its tabs.
    function reconnect(connectionId) {
        if (connectionId === "")
            return;
        const kept = queryCtl.reconnect(connectionId);
        connectionsCtl.tree.reconnect(connectionId);
        if (kept > 0)
            mainLayout.editorArea.announce(qsTr("%n tab(s) kept their session: they are busy or in a transaction.", "", kept));
    }

    // ---- structure tabs (H11 phase 4) ----

    // The table the "Show structure" command acts on: the one of the current data or structure tab,
    // else the one on the current tree node. {openable, hasDdl, connectionId, parts, kind, name}.
    readonly property var structureTarget: {
        void tabsModel.count;
        const row = tabsModel.currentIndex;
        if (tabsModel.isData(row) || tabsModel.isStructure(row)) {
            const kind = tabsModel.objectKindOf(row);
            const relation = ["table", "view", "materializedView"].includes(kind);
            return {
                "openable": relation,
                "hasDdl": !relation,
                "connectionId": tabsModel.connectionIdOf(row),
                "parts": tabsModel.objectPartsOf(row),
                "kind": kind,
                "name": tabsModel.titleOf(row)
            };
        }
        return mainLayout.sidebar.currentObject;
    }

    // Opens (or shows) the structure tab of a table, view or materialized view, or the DDL of a
    // sequence, function, procedure or trigger. `object` is the shape of SchemaTreeModel.objectOf().
    function openStructure(object) {
        if (!object || !object.openable && !object.hasDdl)
            return;
        const row = tabsModel.openStructure(object.connectionId, object.parts, object.kind);
        if (row < 0)
            return;
        mainLayout.editorArea.errorMessage = "";
        mainLayout.editorArea.announce((object.hasDdl === true ? qsTr("%1 opened, DDL") : qsTr("%1 opened, table structure")).arg(object.name));
        Qt.callLater(() => mainLayout.editorRegion.focusDefault());
    }

    // ---- the table editor (H31) ----

    // The table "Edit table…" changes, null when there is none or its engine has no editor.
    readonly property var editableTable: {
        void connectionsCtl.tree.connectedIds;
        const target = structureTarget;
        return target && target.openable === true && target.kind === "table" && connectionsCtl.tree.canEditTables(target.connectionId) ? target : null;
    }
    // Where "New table…" puts it: the database or schema of the current tree node, else the one of
    // the table of the current tab. {connectionId, parts}, or null.
    readonly property var newTableScope: {
        const scope = mainLayout.sidebar.currentTableScope;
        if (scope.valid === true)
            return scope;
        return editableTable ? {
            "connectionId": editableTable.connectionId,
            "parts": editableTable.parts.slice(0, -1)
        } : null;
    }

    function openNewTable(scope) {
        if (!scope)
            return;
        overlays.tableEditorLoader.active = true;
        overlays.tableEditorLoader.item.openFor(scope.connectionId, scope.parts, "");
    }

    function openTableEditor(object) {
        if (!object)
            return;
        overlays.tableEditorLoader.active = true;
        overlays.tableEditorLoader.item.openFor(object.connectionId, object.parts.slice(0, -1), object.parts[object.parts.length - 1]);
    }

    // The table editor changed the database (the tree has already been told): the tabs of the table
    // read it again, and a new or renamed table is shown.
    function tableSaved(connectionId, parts, before) {
        const name = parts[parts.length - 1];
        const created = before.length === 0;
        const same = (a, b) => a.length === b.length && a.every((part, i) => part === b[i]);
        const renamed = !created && !same(parts, before);
        const tabs = [];
        for (let i = 0; i < tabsModel.count; ++i)
            if (tabsModel.connectionIdOf(i) === connectionId && (tabsModel.isData(i) || tabsModel.isStructure(i)) && same(tabsModel.objectPartsOf(i), before))
                tabs.push(tabsModel.idOf(i));
        const structureTabs = tabs.filter(id => tabsModel.isStructure(rowOfTab(id)));
        if (renamed && structureTabs.length > 0) {
            openStructure({
                "connectionId": connectionId,
                "parts": parts,
                "kind": "table",
                "name": name,
                "openable": true
            });
            // A structure tab holds nothing of the user: the one of the old name just goes.
            for (const id of structureTabs)
                tabsModel.closeTab(rowOfTab(id));
        } else if (!renamed) {
            for (const id of tabs) {
                structureCtl.reload(id);
                // Pending changes are the user's: that grid is read again when they say so.
                if (!structureTabs.includes(id) && queryCtl.hasSession(id) && queryCtl.pendingChanges(id) === 0)
                    queryCtl.reload(id);
            }
        }
        if (created || (renamed && structureTabs.length === 0))
            revealObject(connectionId, parts);
        mainLayout.editorArea.announce((created ? qsTr("Table %1 created") : qsTr("Table %1 changed")).arg(name));
    }

    // ---- ER diagram tabs (H29) ----

    // The scope of the diagram the "Show ER diagram" command opens: the database or schema that holds
    // the table of the current data or structure tab or of the current tree node ([db] or [db, schema]);
    // an empty list when there is none.
    readonly property var diagramScope: {
        const target = structureTarget;
        if (!target || target.openable !== true || !target.parts || target.parts.length < 2)
            return [];
        return target.parts.slice(0, target.parts.length - 1);
    }

    function openDiagram() {
        const target = structureTarget;
        if (diagramScope.length === 0)
            return;
        const row = tabsModel.openDiagram(target.connectionId, diagramScope);
        if (row < 0)
            return;
        mainLayout.editorArea.errorMessage = "";
        mainLayout.editorArea.announce(qsTr("ER diagram of %1 opened").arg(diagramScope[diagramScope.length - 1]));
        Qt.callLater(() => mainLayout.editorRegion.focusDefault());
    }

    // ---- migration tabs (H12 phase B) --------------------------------------------------------

    // `migration` is what the tree answers for a migration leaf: {valid, connectionId, database, name, state, batch}.
    function openMigration(migration) {
        if (!migration || !migration.valid)
            return;
        const row = tabsModel.openMigration(migration.connectionId, migration.database, migration.name);
        if (row < 0)
            return;
        mainLayout.editorArea.errorMessage = "";
        mainLayout.editorArea.announce(qsTr("%1 opened, migration").arg(migration.name));
        Qt.callLater(() => mainLayout.editorRegion.focusDefault());
    }

    // The settings of one database's migrations (from its context menu). `scope` is what the tree
    // answers for the node: {valid, connectionId, database, base}.
    function openMigrationSettings(scope) {
        if (!scope || !scope.valid)
            return;
        overlays.migrationSettingsLoader.active = true;
        overlays.migrationSettingsLoader.item.openFor(scope, shell.connectionNameOf(scope.connectionId));
    }

    // A cell being edited is committed before anything reads the pending changes.
    function commitCell() {
        const data = mainLayout.editorArea.currentData;
        if (data && data.grid.editing)
            data.grid.finishEdit(true, 0, 0);
    }

    function askApply(request) {
        overlays.applyConfirmLoader.active = true;
        overlays.applyConfirmLoader.item.openFor(request);
    }

    function previewChanges() {
        commitCell();
        const id = tabsModel.idOf(tabsModel.currentIndex);
        const list = queryCtl.previewStatements(id);
        if (list.length === 0) {
            mainLayout.editorArea.announce(currentEdits.lastError !== "" ? currentEdits.lastError : qsTr("There are no changes to preview."), true);
            return;
        }
        overlays.previewLoader.active = true;
        overlays.previewLoader.item.openFor(id, list);
    }

    function applyChanges() {
        commitCell();
        queryCtl.apply(tabsModel.idOf(tabsModel.currentIndex));
    }

    // Runs `action` for the data tab: at once when nothing is pending, else after asking.
    function askDiscard(action, tabId) {
        const n = queryCtl.pendingChanges(tabId);
        // Closing the tab closes its session: an open transaction is rolled back.
        const tx = action === "close" ? queryCtl.pendingStatements(tabId) : 0;
        if (n === 0 && tx === 0) {
            runDiscard(action, tabId);
            return;
        }
        overlays.discardLoader.active = true;
        overlays.discardLoader.item.openFor(action, tabId, queryCtl.stateOf(tabId) ? tabTitleOf(tabId) : "", n, tx);
    }

    function toggleManualTransactions() {
        const id = mainLayout.editorArea.currentTabId;
        queryCtl.setTransactionMode(id, !queryCtl.current.manualTransaction);
    }

    function tabTitleOf(tabId) {
        for (let i = 0; i < tabsModel.count; ++i)
            if (tabsModel.idOf(i) === tabId)
                return tabsModel.titleOf(i);
        return "";
    }

    function runDiscard(action, tabId) {
        if (action === "close") {
            closeQueryNow(tabId);
        } else if (action === "refresh") {
            queryCtl.reload(tabId);
            mainLayout.editorArea.announce(qsTr("Refreshing %1").arg(tabTitleOf(tabId)));
        } else if (action === "discard") {
            const edits = queryCtl.stateOf(tabId)?.edits;
            if (edits) {
                edits.discardAll();
                edits.lastError = "";
                mainLayout.editorArea.announce(qsTr("Changes discarded"));
            }
        } else if (action === "quit") {
            quitConfirmed = true;
            Window.window.close();
        }
    }

    // A migration is running: closing its tab or the app stops it, so it is asked first (H12 phase C).
    // `after` is "close" (the tab of `tabId`) or "quit".
    function askMigrationRunning(after, tabId, connectionId, database, name) {
        overlays.migrationRunningLoader.active = true;
        overlays.migrationRunningLoader.item.openFor(after, tabId, connectionId, database, name);
    }

    // Window.onClosing asks this: false keeps the window open while the question is shown.
    function canQuit() {
        if (migrationsCtl.anyRunning()) {
            askMigrationRunning("quit", "", "", "", "");
            return false;
        }
        const n = queryCtl.pendingTotal();
        const tx = queryCtl.pendingStatementsTotal();
        if (quitConfirmed || (n === 0 && tx === 0))
            return true;
        overlays.discardLoader.active = true;
        overlays.discardLoader.item.openFor("quit", "", "", n, tx);
        return false;
    }

    // ---- history and saved queries -----------------------------------------------------------

    // Shows the panel on a tab (0 History, 1 Saved) and moves the focus into it.
    function showLibrary(tab) {
        if (!libraryVisible)
            libraryReturn = Window.activeFocusItem;
        sidebarVisible = true;
        mainLayout.libraryLoader.active = true;
        libraryVisible = true;
        library.showTab(tab);
        Qt.callLater(() => {
            if (library)
                library.defaultFocus.forceActiveFocus(Qt.TabFocusReason);
        });
    }

    function hideLibrary() {
        if (!libraryVisible)
            return;
        const inside = isInside(Window.activeFocusItem, mainLayout.libraryLoader);
        library?.closeDialogs();
        const back = libraryReturn;
        libraryReturn = null;
        libraryVisible = false;
        if (inside || regionOf(Window.activeFocusItem) < 0) {
            if (back && back.visible)
                back.forceActiveFocus(Qt.TabFocusReason);
            else
                focusRegion(1);
        }
    }

    // The command: shows the tab, or closes the panel when the focus is already on that tab.
    function toggleLibrary(tab) {
        if (libraryVisible && library && library.tabIndex === tab && isInside(Window.activeFocusItem, mainLayout.libraryLoader))
            hideLibrary();
        else
            showLibrary(tab);
    }

    function isInside(item, ancestor) {
        for (let p = item; p; p = p.parent)
            if (p === ancestor)
                return true;
        return false;
    }

    function connectionNameOf(id) {
        const row = id === "" ? -1 : connectionsCtl.model.indexOf(id);
        return row >= 0 ? connectionsCtl.model.get(row).name : "";
    }

    // One statement ends in a semicolon, so a later one never glues to it (when the last line has
    // a comment the text is left alone: a semicolon there would be part of the comment).
    function terminated(sql) {
        const t = sql.replace(/\s+$/, "");
        const lastLine = t.substring(t.lastIndexOf("\n") + 1);
        return t === "" || t.endsWith(";") || lastLine.includes("--") ? t : t + ";";
    }

    // Adds `sql` at the end of the editor, after what is there, and puts the cursor on it. The text
    // that was there is kept; a semicolon is added after it if it lacks one.
    function appendSql(editor, sql) {
        const edit = editor.edit;
        const text = edit.text;
        const end = text.replace(/\s+$/, "").length;
        if (end === 0) {
            edit.remove(0, edit.length);
        } else {
            const kept = text.substring(0, end);
            if (!kept.endsWith(";") && !kept.substring(kept.lastIndexOf("\n") + 1).includes("--"))
                edit.insert(end, ";");
            edit.insert(edit.length, "\n\n");
        }
        const start = edit.length;
        edit.insert(start, terminated(sql));
        edit.cursorPosition = start;
    }

    // History "Copy to editor" and "Run", and saved query "Open". Run on a tab of another
    // connection would run the statement somewhere the user did not mean: it goes to a new tab
    // of the statement's own connection instead. Returns the editor, null when there is none.
    function insertSql(sql, connectionId, run) {
        let editor = mainLayout.editorArea.currentEditor;
        const own = editor ? mainLayout.editorArea.currentView.connectionId : "";
        const known = connectionId !== "" && connectionsCtl.model.indexOf(connectionId) >= 0;
        const other = run && editor && own !== "" && known && own !== connectionId;
        if (!editor || other) {
            tabsModel.openTab(known ? connectionId : (mainLayout.sidebar.hasCurrent ? mainLayout.sidebar.currentId : ""));
            mainLayout.editorArea.errorMessage = "";
            editor = mainLayout.editorArea.currentEditor;
        }
        if (!editor) {
            mainLayout.editorArea.announce(qsTr("No query is open."), true);
            return null;
        }
        if (run && known && tabsModel.connectionIdOf(tabsModel.currentIndex) === "")
            tabsModel.setConnection(tabsModel.currentIndex, connectionId);
        appendSql(editor, sql);
        if (run) {
            shell.runQuery(false);
        } else {
            mainLayout.editorArea.announce(qsTr("Copied to %1").arg(tabsModel.titleOf(tabsModel.currentIndex)));
            mainLayout.editorRegion.focusDefault();
        }
        return editor;
    }

    function openSaved(sql, connectionId, queryId) {
        // A tab that only holds this saved query is the query: Save writes back to it.
        const blank = mainLayout.editorArea.currentEditor === null || mainLayout.editorArea.currentEditor.edit.text.trim() === "";
        if (!insertSql(sql, connectionId, false))
            return;
        if (blank && queryId)
            tabsModel.linkSavedQuery(tabsModel.currentIndex, queryId);
        const name = connectionNameOf(connectionId);
        // A query for a connection the tab does not have: offered, never forced.
        if (name !== "" && tabsModel.connectionIdOf(tabsModel.currentIndex) === "")
            library?.savedView.showOffer(connectionId, name);
    }

    function useConnection(connectionId) {
        const row = tabsModel.currentIndex;
        if (row < 0 || connectionId === "")
            return;
        tabsModel.setConnection(row, connectionId);
        mainLayout.editorArea.announce(qsTr("%1 now uses connection %2").arg(tabsModel.titleOf(row)).arg(connectionNameOf(connectionId)));
    }

    // Ctrl+S on a query tab: to its file or saved query, else it asks for a file.
    function saveTab(row) {
        const editor = mainLayout.editorArea.currentEditor;
        if (editor && row === tabsModel.currentIndex)
            tabsModel.setText(row, editor.edit.text);
        const result = tabsModel.saveTab(row);
        if (result === "needsPath") {
            overlays.savePickerLoader.active = true;
            overlays.savePickerLoader.item.tabId = tabsModel.idOf(row);
            overlays.savePickerLoader.item.open();
        } else if (result === "library") {
            mainLayout.editorArea.announce(qsTr("Saved query updated"));
        }
    }

    function rowOfTab(tabId) {
        for (let i = 0; i < tabsModel.count; ++i)
            if (tabsModel.idOf(i) === tabId)
                return i;
        return -1;
    }

    function moveCurrentTab(step) {
        const row = tabsModel.currentIndex;
        const to = row + step;
        if (row < 0 || to < 0 || to >= tabsModel.count)
            return;
        tabsModel.moveTab(row, to);
        mainLayout.editorArea.announce(qsTr("%1 moved, tab %2 of %3").arg(tabsModel.titleOf(to)).arg(to + 1).arg(tabsModel.count));
    }

    // "Save current query": the selection, else the statement under the cursor, else all the text.
    function saveCurrentQuery() {
        const editor = mainLayout.editorArea.currentEditor;
        if (!editor) {
            mainLayout.editorArea.announce(qsTr("Open a query to save it."), true);
            return;
        }
        const edit = editor.edit;
        const row = tabsModel.currentIndex;
        let sql = edit.selectedText.replace(/\u2029/g, "\n").trim();
        if (sql === "") {
            const st = tabsModel.statementNow(row, edit.cursorPosition);
            if (st.index >= 0)
                sql = edit.text.substring(st.begin, st.end).trim();
        }
        if (sql === "")
            sql = edit.text.trim();
        if (sql === "") {
            mainLayout.editorArea.announce(qsTr("There is nothing to save."), true);
            return;
        }
        showLibrary(1);
        library.savedView.askSave(sql, tabsModel.connectionIdOf(row));
    }

    function askClearHistory() {
        showLibrary(0);
        library.historyView.askClear();
    }

    // The connection stopped recording history: does the history it already has go too?
    function askDeleteHistory(id, name) {
        overlays.historyOptOutLoader.active = true;
        overlays.historyOptOutLoader.item.openFor(id, name);
    }

    // ---- export (H5) -------------------------------------------------------------------------

    // The dialog is built the first time it is used.
    function openExport() {
        if (!exportCtl.info.available || exportCtl.busy)
            return;
        commitCell();
        overlays.exportLoader.active = true;
        overlays.exportLoader.item.openFor(tabsModel.idOf(tabsModel.currentIndex));
    }

    // The dialog is built the first time it is used. One job at a time: while one runs, the dialog
    // opens on its progress instead.
    function openDump(mode, id, database) {
        overlays.dumpLoader.active = true;
        overlays.dumpLoader.item.openFor(mode, id, database);
    }

    function openSessions(id) {
        overlays.sessionsLoader.active = true;
        overlays.sessionsLoader.item.openFor(id);
    }

    // ---- editor tabs -------------------------------------------------------------------------

    function confirmRun(request) {
        overlays.confirmRunLoader.active = true;
        overlays.confirmRunLoader.item.openFor(request);
    }

    function askVariables(request) {
        overlays.variablesLoader.active = true;
        overlays.variablesLoader.item.openFor(request);
    }

    function askQueryPassword(id, name, retry) {
        overlays.queryPasswordLoader.active = true;
        overlays.queryPasswordLoader.item.openFor(id, name, retry);
    }

    // The SSH tunnel's prompts, for every place that connects (tree, tabs, test): one dialog each,
    // answered through the shared preflight.
    function askSshSecret(id, name, passphrase, retry) {
        overlays.sshSecretLoader.active = true;
        overlays.sshSecretLoader.item.openFor(id, name, retry, passphrase ? "sshPassphrase" : "sshPassword");
    }

    function askHostKey(host, port, keyType, fingerprint) {
        overlays.hostKeyLoader.active = true;
        overlays.hostKeyLoader.item.openFor(host, port, keyType, fingerprint);
    }

    function showHostKeyChanged(host, port, keyType, known, received) {
        overlays.hostKeyLoader.active = true;
        overlays.hostKeyLoader.item.openMismatch(host, port, keyType, known, received);
    }

    function openQuery() {
        // The connection of the current tree node, else the one of the current tab (the model).
        const row = tabsModel.openTab(mainLayout.sidebar.hasCurrent ? mainLayout.sidebar.currentId : "");
        mainLayout.editorArea.errorMessage = "";
        const name = tabsModel.titleOf(row);
        const connection = mainLayout.editorArea.currentEditor?.connectionName ?? "";
        mainLayout.editorArea.announce(connection !== "" ? qsTr("%1 opened, connection %2").arg(name).arg(connection) : qsTr("%1 opened, no connection").arg(name));
        mainLayout.editorRegion.focusDefault();
    }

    // Closes the tab at once, or after confirming when it has text.
    function closeQuery(row) {
        if (row < 0 || row >= tabsModel.count)
            return;
        if (tabsModel.isMigration(row) && migrationsCtl.isRunning(tabsModel.connectionIdOf(row), tabsModel.migrationDatabaseOf(row), tabsModel.titleOf(row))) {
            askMigrationRunning("close", tabsModel.idOf(row), tabsModel.connectionIdOf(row), tabsModel.migrationDatabaseOf(row), tabsModel.titleOf(row));
        } else if (tabsModel.isData(row) || queryCtl.pendingStatements(tabsModel.idOf(row)) > 0) {
            askDiscard("close", tabsModel.idOf(row)); // unsaved edits, or an open transaction
        } else if (tabsModel.hasText(row)) {
            overlays.closeTabLoader.active = true;
            overlays.closeTabLoader.item.openFor(tabsModel.idOf(row), tabsModel.titleOf(row));
        } else {
            closeQueryNow(tabsModel.idOf(row));
        }
    }

    function closeQueryNow(tabId) {
        let row = -1;
        for (let i = 0; i < tabsModel.count; ++i)
            if (tabsModel.idOf(i) === tabId)
                row = i;
        if (row < 0)
            return;
        const name = tabsModel.titleOf(row);
        const inEditor = regionOf(Window.activeFocusItem) === 1;
        tabsModel.closeTab(row);
        mainLayout.editorArea.errorMessage = "";
        mainLayout.editorArea.announce(qsTr("%1 closed").arg(name));
        // The focus was in the tab that is gone (or in the dialog that closed it): the editor
        // that is now current takes it.
        if (inEditor || regionOf(Window.activeFocusItem) < 0)
            Qt.callLater(() => mainLayout.editorRegion.focusDefault());
    }

    function cycleQuery(step) {
        tabsModel.cycle(step);
        if (tabsModel.count > 0)
            mainLayout.editorArea.announce(qsTr("%1, tab %2 of %3").arg(tabsModel.titleOf(tabsModel.currentIndex)).arg(tabsModel.currentIndex + 1).arg(tabsModel.count));
    }

    // Marks what runs and runs it: QueryController hooks tabsModel.runRequested, which `run`
    // emits, and announces the start. Only a plan that cannot run is said here.
    function runQuery(all, append) {
        const editor = mainLayout.editorArea.currentEditor;
        const position = editor ? editor.edit.cursorPosition : 0;
        const plan = all && editor
            ? tabsModel.runSelection(tabsModel.currentIndex, position, editor.edit.selectionStart, editor.edit.selectionEnd)
            : tabsModel.run(tabsModel.currentIndex, all, position, append === true);
        if (!plan.ok)
            mainLayout.editorArea.announce(plan.message);
        else if (editor)
            editor.mark(plan.ranges);
        return plan;
    }

    // Explain (the plan, nothing runs) or Explain analyze (the query runs, after a confirmation) of
    // the statement under the cursor, like Run. QueryController answers {ok, message, ranges}; what it
    // refuses it also writes in the Plan tab.
    function explainQuery(analyze) {
        const editor = mainLayout.editorArea.currentEditor;
        const result = queryCtl.explain(tabsModel.idOf(tabsModel.currentIndex), analyze, editor ? editor.edit.cursorPosition : 0);
        if (!result.ok)
            mainLayout.editorArea.announce(result.message);
        else if (editor)
            editor.mark(result.ranges);
        return result;
    }

    function askAnalyze(request) {
        overlays.confirmAnalyzeLoader.active = true;
        overlays.confirmAnalyzeLoader.item.openFor(request);
    }

    // A plan was asked for in `tabId`: its tab comes to the front and takes the focus (the tree, as
    // soon as there is one).
    function showPlan(tabId) {
        if (queryCtl.stateOf(tabId) !== queryCtl.current)
            return;
        resultsVisible = true;
        mainLayout.resultsPanel.showPlan();
        focusRegion(2);
    }

    // Mod+Space: the suggestions of the current editor.
    function showSuggestions() {
        const editor = mainLayout.editorArea.currentEditor;
        if (editor)
            editor.suggest();
        else
            mainLayout.editorArea.announce(qsTr("No query is open."));
    }

    // One query tab per file, for the connection a new query would get.
    function openSqlFiles(urls) {
        tabsModel.openSqlFiles(mainLayout.sidebar.hasCurrent ? mainLayout.sidebar.currentId : "", urls);
    }

    // Mod+F: find and replace in the current editor.
    function findInEditor() {
        const editor = mainLayout.editorArea.currentEditor;
        if (editor)
            editor.openFind();
        else
            mainLayout.editorArea.announce(qsTr("No query is open."));
    }

    // Mod+Shift+F: formats the SQL of the current editor.
    function formatEditorSql() {
        const editor = mainLayout.editorArea.currentEditor;
        if (editor)
            editor.formatSql();
        else
            mainLayout.editorArea.announce(qsTr("No query is open."));
    }

    // Drops what autocompletion cached about the connection of the current tab.
    function refreshMetadata() {
        const id = tabsModel.connectionIdOf(tabsModel.currentIndex);
        if (id === "")
            return;
        completionCtl.invalidate(id);
        mainLayout.editorArea.announce(qsTr("Metadata refreshed"));
    }

    // The palette's "@": shows a table or view in the tree and moves the focus there.
    function revealObject(connectionId, parts) {
        sidebarVisible = true;
        connectionsCtl.tree.reveal(connectionId, parts);
    }

    // Esc in the editor or the results region cancels a running query; otherwise it is left alone.
    function cancelOnEscape(event) {
        const migration = mainLayout.editorArea.currentMigration;
        if (migration !== null && migration.running) {
            event.accepted = true;
            migration.cancelRun();
            return;
        }
        // "Count rows" of a data tab: it is not a run, but it is stopped the same way.
        if (queryCtl.current.counting) {
            event.accepted = true;
            queryCtl.cancelCount(tabsModel.idOf(tabsModel.currentIndex));
            return;
        }
        event.accepted = queryCtl.current.running;
        if (event.accepted)
            queryCtl.cancelCurrent();
    }

    function regionOf(item) {
        for (let p = item; p; p = p.parent) {
            // The assistant sits beside the editor and belongs to its region.
            if (p === mainLayout.assistant)
                return 1;
            const i = regions.indexOf(p);
            if (i >= 0)
                return i;
        }
        return -1;
    }

    function focusRegion(index) {
        if (index === 0)
            sidebarVisible = true;
        else if (index === 2)
            resultsVisible = true;
        regions[index].focusDefault();
    }

    function cycleRegion(step) {
        const n = regions.length;
        const current = regionOf(Window.activeFocusItem);
        const from = current >= 0 ? current : (step > 0 ? -1 : 0);
        for (let k = 1; k <= n; ++k) {
            const j = ((from + step * k) % n + n) % n;
            if (regions[j].visible) {
                focusRegion(j);
                return;
            }
        }
    }

    // A pane that is about to disappear must not take the focus with it.
    function leaveRegion(index) {
        if (regionOf(Window.activeFocusItem) === index)
            focusRegion(1);
    }

    function toggleSidebar() {
        if (sidebarVisible)
            leaveRegion(0);
        sidebarVisible = !sidebarVisible;
    }

    function toggleResults() {
        if (resultsVisible)
            leaveRegion(2);
        resultsVisible = !resultsVisible;
    }

    function resetLayout() {
        hideLibrary();
        saveLayout.stop();
        for (const key of ["sidebarVisible", "resultsVisible", "sidebarWidth", "resultsHeight", "aiChatWidth", "recordPanelWidth"])
            LayoutStore.remove(key);
        mainLayout.editorArea.closeAllChats();
        mainLayout.editorArea.resetRecordPanels();
        mainLayout.editorArea.panes.reset();
        mainLayout.editorArea.resetChatWidth();
        sidebarVisible = true;
        if (resultsVisible)
            leaveRegion(2);
        queryCtl.setAllPanelsOpen(false);
        resultsVisible = false;
        mainLayout.sidebarRegion.T.SplitView.preferredWidth = defaultSidebarWidth;
        mainLayout.resultsRegion.T.SplitView.preferredHeight = defaultResultsHeight;
    }

    onSidebarVisibleChanged: LayoutStore.setValue("sidebarVisible", sidebarVisible)

    // Another tab comes to the front, or its panel opens by itself: the window follows.
    function followPanel() {
        const open = queryCtl.current.panelOpen;
        if (resultsVisible && !open)
            leaveRegion(2);
        resultsVisible = open;
    }

    Connections {
        target: queryCtl

        function onCurrentChanged() {
            shell.followPanel();
        }
    }

    Connections {
        target: queryCtl.current

        function onPanelOpenChanged() {
            shell.followPanel();
        }
    }

    Component.onCompleted: {
        for (const c of ownCommands)
            CommandRegistry.registerCommand(c);
        // After the commands exist, so the shortcuts of the layout file find them.
        LayoutConfig.attach(CommandRegistry, Theme);
        modsCtl.attach(CommandRegistry, Theme);
        LayoutConfig.start();
        // The rows a data tab loads when its table opens: a setting, brought into range.
        const stored = parseInt(LayoutStore.value("dataPageRows", queryCtl.dataPageRows), 10);
        if (!isNaN(stored))
            queryCtl.dataPageRows = stored;
    }
    Component.onDestruction: {
        tabsModel.flush();
        for (const c of ownCommands)
            CommandRegistry.unregisterCommand(c.commandId);
    }

    // The layout file (docs/LAYOUTS.md): only the keys it sets arrive, on start and on each save.
    // Sizes go through LayoutStore too, so the next start keeps them until the file changes.
    Connections {
        target: LayoutConfig

        function onApplyRequested(values) {
            if (values.sidebarVisible !== undefined)
                shell.sidebarVisible = values.sidebarVisible;
            if (values.resultsVisible !== undefined) {
                queryCtl.setAllPanelsOpen(values.resultsVisible);
                shell.followPanel();
            }
            if (values.sidebarWidth !== undefined) {
                LayoutStore.setValue("sidebarWidth", values.sidebarWidth);
                mainLayout.sidebarRegion.T.SplitView.preferredWidth = values.sidebarWidth;
            }
            if (values.resultsHeight !== undefined) {
                LayoutStore.setValue("resultsHeight", values.resultsHeight);
                mainLayout.resultsRegion.T.SplitView.preferredHeight = values.resultsHeight;
            }
            // These panels read their width when they open.
            if (values.aiChatWidth !== undefined)
                LayoutStore.setValue("aiChatWidth", values.aiChatWidth);
            if (values.recordWidth !== undefined)
                LayoutStore.setValue("recordPanelWidth", values.recordWidth);
        }
    }

    // Waits for the layout to settle after a resize, then stores the sizes of the visible panes.
    Timer {
        id: saveLayout

        interval: 300
        onTriggered: {
            if (mainLayout.sidebarRegion.visible)
                LayoutStore.setValue("sidebarWidth", Math.round(mainLayout.sidebarRegion.width));
            if (mainLayout.resultsRegion.visible)
                LayoutStore.setValue("resultsHeight", Math.round(mainLayout.resultsRegion.height));
        }
    }

    // ---- connections -------------------------------------------------------------------------

    // Before the ConnectionController: the sessions' code lives in its plugins, and children are
    // destroyed in creation order.
    QueryController {
        id: queryCtl

        tabs: tabsModel
        history: historyModel

        onAnnouncement: (text, assertive) => mainLayout.editorArea.announce(text, assertive)
        onDataPageRowsChanged: LayoutStore.setValue("dataPageRows", dataPageRows)
        onConfirmationRequested: request => shell.confirmRun(request)
        onVariablesRequested: request => shell.askVariables(request)
        onAnalyzeConfirmationRequested: request => shell.askAnalyze(request)
        onPlanRequested: tabId => shell.showPlan(tabId)
        onPasswordRequested: (id, name, retry) => shell.askQueryPassword(id, name, retry)
        onApplyConfirmationRequested: request => shell.askApply(request)
        // CREATE, ALTER, DROP: the tables autocompletion knows are stale.
        onSchemaChanged: connectionId => completionCtl.invalidate(connectionId)
    }

    // Before the ConnectionController, like QueryController: its session lives in the plugins.
    ExportController {
        id: exportCtl

        queries: queryCtl
    }

    // Before the ConnectionController too: it owns the DumpRunner and a schema adapter.
    DumpController {
        id: dumpCtl

        connections: connectionsCtl
        onPasswordRequested: (id, name, retry) => {
            overlays.dumpPasswordLoader.active = true;
            overlays.dumpPasswordLoader.item.openFor(id, name, retry);
        }
    }

    ConnectionController {
        id: connectionsCtl

        databasePath: shell.databasePath
        providerDirectory: shell.providerDirectory

        onConnectionSaved: id => mainLayout.sidebar.selectId(id)
        // The copy has no password or SSH secret (they are never copied): when it needs one, the
        // edit dialog opens and says so.
        onConnectionDuplicated: id => {
            mainLayout.sidebar.selectId(id);
            const copy = connectionsCtl.model.get(connectionsCtl.model.indexOf(id));
            if (copy.passwordMode === 1 || copy.sshSecretSaved)
                shell.openConnectionDialog(id, true);
        }
        onConnectionRemoved: Qt.callLater(keepFocus)
        onFolderRemoved: Qt.callLater(keepFocus)

        // The tree goes with its last row, and the focus must not go with it.
        function keepFocus() {
            if (shell.regionOf(shell.Window.activeFocusItem) < 0)
                shell.focusRegion(0);
        }
    }

    // .sql and data files (CSV, TSV, XLSX) dragged in from outside; anything else is left to what
    // is under the pointer.
    DropArea {
        anchors.fill: parent
        z: 1000
        keys: ["text/uri-list"]

        function sqlFiles(urls) {
            return urls.filter(url => url.toString().toLowerCase().endsWith(".sql"));
        }

        function dataFiles(urls) {
            return urls.filter(url => /^file:.*\.(csv|tsv|xlsx)$/i.test(url.toString()));
        }

        onEntered: drag => drag.accepted = sqlFiles(drag.urls).length + dataFiles(drag.urls).length > 0
        onDropped: drop => {
            const sql = sqlFiles(drop.urls);
            const data = dataFiles(drop.urls);
            if (sql.length > 0)
                shell.openSqlFiles(sql);
            if (data.length > 0)
                shell.openDataFiles(data);
            drop.accept(Qt.CopyAction);
        }
    }

    EditorTabsModel {
        id: tabsModel

        connections: connectionsCtl
        databasePath: shell.databasePath
    }

    // The stores are created when first used (the first statement, or the first time the panel
    // opens), never at startup.
    HistoryModel {
        id: historyModel

        connections: connectionsCtl
        databasePath: shell.databasePath
        // A failed write must not interrupt: it is said politely and the list stays as it is.
        onFailed: (message, detail) => mainLayout.editorArea.announce(message, false)
    }

    SavedQueriesModel {
        id: savedModel

        connections: connectionsCtl
        databasePath: shell.databasePath
    }

    Connections {
        target: tabsModel

        function onSavedQuerySaveRequested(tabId, savedQueryId, sql) {
            if (!savedModel.updateSql(savedQueryId, sql))
                tabsModel.unlinkSavedQuery(tabId);
        }

        function onFileSaved(fileName) {
            mainLayout.editorArea.announce(qsTr("Saved to %1").arg(fileName));
        }

        function onSaveConflict(tabId, fileName) {
            overlays.saveConflictLoader.active = true;
            overlays.saveConflictLoader.item.openFor(tabId, fileName);
        }
    }

    Connections {
        target: connectionsCtl

        function onHistoryDisabled(id, name) {
            Qt.callLater(() => shell.askDeleteHistory(id, name));
        }
    }

    Connections {
        target: connectionsCtl.model

        function onDataChanged() {
            shell.connectionsRevision++;
        }

        function onModelReset() {
            shell.connectionsRevision++;
        }

        // The chooser of the toolbar finds its row again with indexOf().
        function onRowsMoved() {
            shell.connectionsRevision++;
        }
    }

    // Autocompletion: a cache per connection, filled on first use (nothing is read before).
    CompletionController {
        id: completionCtl

        tabs: tabsModel
    }

    // The provider scan and the store threads start after the first frame, never before it.
    Connections {
        target: shell.Window.window
        enabled: !connectionsCtl.started

        function onFrameSwapped() {
            connectionsCtl.start();
            tabsModel.start();
            migrationsCtl.start();
            modsCtl.start();
        }
    }

    // The JavaScript mods: nothing is read before the first frame and no mod runs until the user
    // activates it from the console.
    ModController {
        id: modsCtl

        tabs: tabsModel
        queries: queryCtl
        completion: completionCtl

        onAnnouncement: (text, assertive) => mainLayout.editorArea.announce(text, assertive)
        onPermissionRequested: request => shell.askModPermission(request)
    }

    MigrationController {
        id: migrationsCtl

        connections: connectionsCtl
    }

    // The structure (describe) of the tables of the tabs: the foreign keys of a data tab, the page of a
    // structure tab. Nothing is read until a tab asks.
    StructureController {
        id: structureCtl

        connections: connectionsCtl
        tabs: tabsModel
        queries: queryCtl

        onAnnouncement: (text, assertive) => mainLayout.editorArea.announce(text, assertive)
    }

    // H32: the sessions of a server. Nothing is read until its dialog opens.
    SessionsController {
        id: sessionsCtl

        connections: connectionsCtl
        // With the dialog closed (it says them itself): a session that was still being ended.
        onAnnouncement: (text, assertive) => {
            if (!shell.sessionsDialog?.visible)
                mainLayout.editorArea.announce(text, assertive);
        }
    }

    // H29: the tables and foreign keys of the ER diagram tabs. Nothing is read until a tab asks.
    ErDiagramController {
        id: diagramCtl

        connections: connectionsCtl
        tabs: tabsModel

        onAnnouncement: (text, assertive) => mainLayout.editorArea.announce(text, assertive)
    }

    // H13: the object does nothing until a dialog asks (no process, no disk, nothing at startup).
    AiController {
        id: aiCtl

        connections: connectionsCtl
        tabs: tabsModel
        queries: queryCtl
        completion: completionCtl
    }

    // Run and Rollback wait here: the controller does not execute until the dialog says so.
    Connections {
        target: migrationsCtl

        function onRunChanged(connectionId, database, name) {
            if (migrationsCtl.runOf(connectionId, database, name).state !== "awaitingConfirm")
                return;
            const info = migrationsCtl.confirmationOf(connectionId, database, name);
            if (!info.title) {
                migrationsCtl.decline(connectionId, database, name);
                return;
            }
            overlays.migrationConfirmLoader.active = true;
            overlays.migrationConfirmLoader.item.openFor(connectionId, database, name, info);
        }
    }

    // Typed text is saved a second after the last edit; this covers quitting inside that second.
    Connections {
        target: Qt.application

        function onAboutToQuit() {
            tabsModel.flush();
        }
    }

    // ---- commands ----------------------------------------------------------------------------

    // Every action of the window as a Command; the file keeps them apart from the layout.
    MainCommands {
        id: commands

        shell: shell
    }

    Instantiator {
        model: CommandRegistry.commands

        delegate: Shortcut {
            required property var modelData

            sequences: modelData.sequences
            enabled: modelData.enabled
            onActivated: CommandRegistry.trigger(modelData.commandId)
        }
    }

    // F10 opens the first menu (a Shortcut: it also works from inside the editor and the grid).
    Shortcut {
        sequence: "F10"
        onActivated: mainLayout.menuBar.activate()
    }

    // The table or view the palette chose: its branch opens in the tree and takes the focus.
    Connections {
        target: connectionsCtl.tree

        function onRevealed(target, ancestors) {
            mainLayout.sidebar.revealIndex(target, ancestors);
        }
    }

    // ---- layout ------------------------------------------------------------------------------

    MainLayout {
        id: mainLayout

        shell: shell
    }

    // ---- overlays ----------------------------------------------------------------------------

    // The dialogs and pickers, created on first use; the loaders are read as overlays.xLoader.
    MainOverlays {
        id: overlays

        shell: shell
    }
}
