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
    readonly property list<Item> regions: [sidebarRegion, editorRegion, resultsRegion, statusRegion]
    readonly property list<Command> ownCommands: commands.all
    // Overlays are created on first use (and preloaded when idle) to keep them off the startup
    // path; each is null until then.
    readonly property Item overlayItem: T.Overlay.overlay
    readonly property var paletteDialog: overlays.paletteLoader.item
    readonly property var settingsDialog: overlays.settingsLoader.item
    readonly property var aboutDialog: overlays.aboutLoader.item
    readonly property var connectionDialog: overlays.connectionLoader.item
    readonly property var deleteDialog: overlays.deleteLoader.item
    readonly property var closeTabDialog: overlays.closeTabLoader.item
    readonly property var confirmRunDialog: overlays.confirmRunLoader.item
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
    readonly property var dumpDialog: overlays.dumpLoader.item
    readonly property alias dumper: dumpCtl
    readonly property var filePicker: overlays.pickerLoader.item
    readonly property alias connections: connectionsCtl
    readonly property alias sidebar: sidebar
    readonly property alias editorTabs: tabsModel
    readonly property alias historyModel: historyModel
    readonly property alias savedModel: savedModel
    // The History / Saved panel, under the schema tree: null until it is shown for the first time.
    readonly property var library: libraryLoader.item
    readonly property var historyOptOutDialog: overlays.historyOptOutLoader.item
    readonly property alias editorArea: editorArea
    readonly property alias queries: queryCtl
    readonly property alias migrations: migrationsCtl
    readonly property alias structure: structureCtl
    readonly property alias ai: aiCtl
    readonly property alias completion: completionCtl
    readonly property alias resultsPanel: resultsPanel
    readonly property alias statusItem: statusItem
    readonly property alias menuBar: menuBar
    readonly property alias toolbarArea: toolbarArea
    readonly property var paletteLoader: overlays.paletteLoader
    readonly property var settingsLoader: overlays.settingsLoader
    readonly property var aboutLoader: overlays.aboutLoader
    readonly property var updateLoader: overlays.updateLoader
    readonly property var pickerLoader: overlays.pickerLoader
    // The connection chooser of the current editor tab, in the toolbar.
    readonly property alias connectionCombo: connectionCombo
    // Where the connections live; empty = the application's own. Tests use a temporary one.
    property string databasePath: ""
    property string providerDirectory: ""
    property bool sidebarVisible: shell.flag("sidebarVisible", true)
    // Not remembered between runs: the panel starts closed and opens when a query ends or an
    // error arrives (see the Connections on the messages below).
    property bool resultsVisible: false
    // Not remembered between runs: the panel starts closed so it adds nothing to the startup.
    property bool libraryVisible: false
    // Bumped when a connection changes, so the status bar re-reads "history off".
    property int connectionsRevision: 0
    readonly property bool tabHistoryOff: {
        shell.connectionsRevision;
        const id = editorArea.currentView?.connectionId ?? "";
        const row = id === "" ? -1 : connectionsCtl.model.indexOf(id);
        return row >= 0 && connectionsCtl.model.get(row).recordHistory === false;
    }
    // The current editor tab's engine can show a query plan (Capability::Explain).
    readonly property bool explainAvailable: {
        shell.connectionsRevision;
        const editor = editorArea.currentEditor;
        return editor !== null && editor.connectionId !== "" && queryCtl.supportsExplain(editor.connectionId);
    }
    readonly property string selectedSummary: sidebar.hasCurrent ? qsTr("Selected connection: %1").arg(sidebar.currentName) + (sidebar.currentProduction ? ", " + qsTr("production") : "") : ""
    readonly property string cursorSummary: editorArea.currentEditor ? qsTr("Ln %1, Col %2").arg(editorArea.currentEditor.line).arg(editorArea.currentEditor.column) : ""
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

    function openConnectionDialog(id, copied) {
        overlays.connectionLoader.active = true;
        overlays.connectionLoader.item.openFor(id, copied === true);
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
    readonly property bool dataEditable: editorArea.currentData !== null && currentEdits.editable && !currentEdits.saving && !currentEdits.reloading
    readonly property bool dataPending: editorArea.currentData !== null && currentEdits.pendingCount > 0 && !currentEdits.saving && !currentEdits.reloading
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
        editorArea.errorMessage = "";
        editorArea.announce(qsTr("%1 opened, table data").arg(object.name));
        Qt.callLater(() => editorRegion.focusDefault());
    }

    // ---- structure tabs (H11 phase 4) ----

    // The table the "Show structure" command acts on: the one of the current data or structure tab,
    // else the one on the current tree node. {openable, connectionId, parts, kind, name}.
    readonly property var structureTarget: {
        void tabsModel.count;
        const row = tabsModel.currentIndex;
        if (tabsModel.isData(row) || tabsModel.isStructure(row))
            return {
                "openable": true,
                "connectionId": tabsModel.connectionIdOf(row),
                "parts": tabsModel.objectPartsOf(row),
                "kind": tabsModel.objectKindOf(row),
                "name": tabsModel.titleOf(row)
            };
        return sidebar.currentObject;
    }

    // Opens (or shows) the structure tab of a table, view or materialized view. `object` is the tree's
    // shape: {openable, connectionId, parts, kind, name}.
    function openStructure(object) {
        if (!object || !object.openable)
            return;
        const row = tabsModel.openStructure(object.connectionId, object.parts, object.kind);
        if (row < 0)
            return;
        editorArea.errorMessage = "";
        editorArea.announce(qsTr("%1 opened, table structure").arg(object.name));
        Qt.callLater(() => editorRegion.focusDefault());
    }

    // ---- migration tabs (H12 phase B) --------------------------------------------------------

    // `migration` is what the tree answers for a migration leaf: {valid, connectionId, database, name, state, batch}.
    function openMigration(migration) {
        if (!migration || !migration.valid)
            return;
        const row = tabsModel.openMigration(migration.connectionId, migration.database, migration.name);
        if (row < 0)
            return;
        editorArea.errorMessage = "";
        editorArea.announce(qsTr("%1 opened, migration").arg(migration.name));
        Qt.callLater(() => editorRegion.focusDefault());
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
        const data = editorArea.currentData;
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
            editorArea.announce(currentEdits.lastError !== "" ? currentEdits.lastError : qsTr("There are no changes to preview."), true);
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
        if (n === 0) {
            runDiscard(action, tabId);
            return;
        }
        overlays.discardLoader.active = true;
        overlays.discardLoader.item.openFor(action, tabId, queryCtl.stateOf(tabId) ? tabTitleOf(tabId) : "", n);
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
            editorArea.announce(qsTr("Refreshing %1").arg(tabTitleOf(tabId)));
        } else if (action === "discard") {
            const edits = queryCtl.stateOf(tabId)?.edits;
            if (edits) {
                edits.discardAll();
                edits.lastError = "";
                editorArea.announce(qsTr("Changes discarded"));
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
        if (quitConfirmed || n === 0)
            return true;
        overlays.discardLoader.active = true;
        overlays.discardLoader.item.openFor("quit", "", "", n);
        return false;
    }

    // ---- history and saved queries -----------------------------------------------------------

    // Shows the panel on a tab (0 History, 1 Saved) and moves the focus into it.
    function showLibrary(tab) {
        if (!libraryVisible)
            libraryReturn = Window.activeFocusItem;
        sidebarVisible = true;
        libraryLoader.active = true;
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
        const inside = isInside(Window.activeFocusItem, libraryLoader);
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
        if (libraryVisible && library && library.tabIndex === tab && isInside(Window.activeFocusItem, libraryLoader))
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
        let editor = editorArea.currentEditor;
        const own = editor ? editorArea.currentView.connectionId : "";
        const known = connectionId !== "" && connectionsCtl.model.indexOf(connectionId) >= 0;
        const other = run && editor && own !== "" && known && own !== connectionId;
        if (!editor || other) {
            tabsModel.openTab(known ? connectionId : (sidebar.hasCurrent ? sidebar.currentId : ""));
            editorArea.errorMessage = "";
            editor = editorArea.currentEditor;
        }
        if (!editor) {
            editorArea.announce(qsTr("No query is open."), true);
            return null;
        }
        if (run && known && tabsModel.connectionIdOf(tabsModel.currentIndex) === "")
            tabsModel.setConnection(tabsModel.currentIndex, connectionId);
        appendSql(editor, sql);
        if (run) {
            shell.runQuery(false);
        } else {
            editorArea.announce(qsTr("Copied to %1").arg(tabsModel.titleOf(tabsModel.currentIndex)));
            editorRegion.focusDefault();
        }
        return editor;
    }

    function openSaved(sql, connectionId) {
        if (!insertSql(sql, connectionId, false))
            return;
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
        editorArea.announce(qsTr("%1 now uses connection %2").arg(tabsModel.titleOf(row)).arg(connectionNameOf(connectionId)));
    }

    // "Save current query": the selection, else the statement under the cursor, else all the text.
    function saveCurrentQuery() {
        const editor = editorArea.currentEditor;
        if (!editor) {
            editorArea.announce(qsTr("Open a query to save it."), true);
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
            editorArea.announce(qsTr("There is nothing to save."), true);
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

    // ---- editor tabs -------------------------------------------------------------------------

    function confirmRun(request) {
        overlays.confirmRunLoader.active = true;
        overlays.confirmRunLoader.item.openFor(request);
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
        const row = tabsModel.openTab(sidebar.hasCurrent ? sidebar.currentId : "");
        editorArea.errorMessage = "";
        const name = tabsModel.titleOf(row);
        const connection = editorArea.currentEditor?.connectionName ?? "";
        editorArea.announce(connection !== "" ? qsTr("%1 opened, connection %2").arg(name).arg(connection) : qsTr("%1 opened, no connection").arg(name));
        editorRegion.focusDefault();
    }

    // Closes the tab at once, or after confirming when it has text.
    function closeQuery(row) {
        if (row < 0 || row >= tabsModel.count)
            return;
        if (tabsModel.isMigration(row) && migrationsCtl.isRunning(tabsModel.connectionIdOf(row), tabsModel.migrationDatabaseOf(row), tabsModel.titleOf(row))) {
            askMigrationRunning("close", tabsModel.idOf(row), tabsModel.connectionIdOf(row), tabsModel.migrationDatabaseOf(row), tabsModel.titleOf(row));
        } else if (tabsModel.isData(row)) {
            askDiscard("close", tabsModel.idOf(row));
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
        editorArea.errorMessage = "";
        editorArea.announce(qsTr("%1 closed").arg(name));
        // The focus was in the tab that is gone (or in the dialog that closed it): the editor
        // that is now current takes it.
        if (inEditor || regionOf(Window.activeFocusItem) < 0)
            Qt.callLater(() => editorRegion.focusDefault());
    }

    function cycleQuery(step) {
        tabsModel.cycle(step);
        if (tabsModel.count > 0)
            editorArea.announce(qsTr("%1, tab %2 of %3").arg(tabsModel.titleOf(tabsModel.currentIndex)).arg(tabsModel.currentIndex + 1).arg(tabsModel.count));
    }

    // Marks what runs and runs it: QueryController hooks tabsModel.runRequested, which `run`
    // emits, and announces the start. Only a plan that cannot run is said here.
    function runQuery(all) {
        const editor = editorArea.currentEditor;
        const position = editor ? editor.edit.cursorPosition : 0;
        const plan = all && editor
            ? tabsModel.runSelection(tabsModel.currentIndex, position, editor.edit.selectionStart, editor.edit.selectionEnd)
            : tabsModel.run(tabsModel.currentIndex, all, position);
        if (!plan.ok)
            editorArea.announce(plan.message);
        else if (editor)
            editor.mark(plan.ranges);
        return plan;
    }

    // Explain (the plan, nothing runs) or Explain analyze (the query runs, after a confirmation) of
    // the statement under the cursor, like Run. QueryController answers {ok, message, ranges}; what it
    // refuses it also writes in the Plan tab.
    function explainQuery(analyze) {
        const editor = editorArea.currentEditor;
        const result = queryCtl.explain(tabsModel.idOf(tabsModel.currentIndex), analyze, editor ? editor.edit.cursorPosition : 0);
        if (!result.ok)
            editorArea.announce(result.message);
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
        resultsPanel.showPlan();
        focusRegion(2);
    }

    // Mod+Space: the suggestions of the current editor.
    function showSuggestions() {
        const editor = editorArea.currentEditor;
        if (editor)
            editor.suggest();
        else
            editorArea.announce(qsTr("No query is open."));
    }

    // Drops what autocompletion cached about the connection of the current tab.
    function refreshMetadata() {
        const id = tabsModel.connectionIdOf(tabsModel.currentIndex);
        if (id === "")
            return;
        completionCtl.invalidate(id);
        editorArea.announce(qsTr("Metadata refreshed"));
    }

    // The palette's "@": shows a table or view in the tree and moves the focus there.
    function revealObject(connectionId, parts) {
        sidebarVisible = true;
        connectionsCtl.tree.reveal(connectionId, parts);
    }

    // Esc in the editor or the results region cancels a running query; otherwise it is left alone.
    function cancelOnEscape(event) {
        const migration = editorArea.currentMigration;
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
        editorArea.closeAllChats();
        editorArea.resetRecordPanels();
        editorArea.resetChatWidth();
        sidebarVisible = true;
        if (resultsVisible)
            leaveRegion(2);
        resultsVisible = false;
        sidebarRegion.T.SplitView.preferredWidth = defaultSidebarWidth;
        resultsRegion.T.SplitView.preferredHeight = defaultResultsHeight;
    }

    onSidebarVisibleChanged: LayoutStore.setValue("sidebarVisible", sidebarVisible)

    // A query of the editor ends (its statement message) or anything fails: the panel opens. The
    // rows of a data tab go in the editor region, so only its errors and notices open it. A manual
    // close stands until the next message.
    Connections {
        target: queryCtl.current.messages

        function onAppended(kind) {
            if (queryCtl.current.edits.active && kind !== "error" && kind !== "notice")
                return;
            shell.resultsVisible = true;
        }
    }

    Component.onCompleted: {
        for (const c of ownCommands)
            CommandRegistry.registerCommand(c);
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

    // Waits for the layout to settle after a resize, then stores the sizes of the visible panes.
    Timer {
        id: saveLayout

        interval: 300
        onTriggered: {
            if (sidebarRegion.visible)
                LayoutStore.setValue("sidebarWidth", Math.round(sidebarRegion.width));
            if (resultsRegion.visible)
                LayoutStore.setValue("resultsHeight", Math.round(resultsRegion.height));
        }
    }

    // ---- connections -------------------------------------------------------------------------

    // Before the ConnectionController: the sessions' code lives in its plugins, and children are
    // destroyed in creation order.
    QueryController {
        id: queryCtl

        tabs: tabsModel
        history: historyModel

        onAnnouncement: (text, assertive) => editorArea.announce(text, assertive)
        onDataPageRowsChanged: LayoutStore.setValue("dataPageRows", dataPageRows)
        onConfirmationRequested: request => shell.confirmRun(request)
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

        onConnectionSaved: id => sidebar.selectId(id)
        // The copy has no password or SSH secret (they are never copied): when it needs one, the
        // edit dialog opens and says so.
        onConnectionDuplicated: id => {
            sidebar.selectId(id);
            const copy = connectionsCtl.model.get(connectionsCtl.model.indexOf(id));
            if (copy.passwordMode === 1 || copy.sshSecretSaved)
                shell.openConnectionDialog(id, true);
        }
        onConnectionRemoved: Qt.callLater(() => {
            if (shell.regionOf(shell.Window.activeFocusItem) < 0)
                shell.focusRegion(0);
        })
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
        onFailed: (message, detail) => editorArea.announce(message, false)
    }

    SavedQueriesModel {
        id: savedModel

        connections: connectionsCtl
        databasePath: shell.databasePath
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
        }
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

        onAnnouncement: (text, assertive) => editorArea.announce(text, assertive)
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
        onActivated: menuBar.activate()
    }

    // A toolbar button for a Command: name, tooltip shortcut, enabled and toggle state follow it.
    component CommandButton: IconButton {
        required property Command command

        accessibleName: command.title
        shortcutText: command.shortcutText
        enabled: command.enabled
        Accessible.checkable: command.checkable
        Accessible.checked: command.checked
        onClicked: CommandRegistry.trigger(command.commandId)
    }

    // A thin rule between groups of buttons; decoration only.
    component ToolSeparator: Item {
        implicitWidth: Theme.spacing * 2 + 1
        implicitHeight: Theme.controlHeight

        Rectangle {
            anchors.centerIn: parent
            width: 1
            height: parent.height * 0.6
            color: Theme.borderStrong
        }
    }

    // The table or view the palette chose: its branch opens in the tree and takes the focus.
    Connections {
        target: connectionsCtl.tree

        function onRevealed(target, ancestors) {
            sidebar.revealIndex(target, ancestors);
        }
    }

    // ---- layout ------------------------------------------------------------------------------

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        AppMenuBar {
            id: menuBar

            Layout.fillWidth: true
        }

        Rectangle {
            id: toolbarArea

            Layout.fillWidth: true
            implicitHeight: toolbar.implicitHeight + Theme.spacing * 2
            color: Theme.bgSurface

            Accessible.role: Accessible.ToolBar
            Accessible.name: qsTr("Toolbar")

            // Bottom edge, so the toolbar is delimited without relying on the fill color.
            Rectangle {
                anchors.bottom: parent.bottom
                width: parent.width
                height: 1
                color: Theme.borderDefault
            }

            // The frequent actions, icon only; every other command is in the menus and the palette.
            RowLayout {
                id: toolbar

                anchors.fill: parent
                anchors.margins: Theme.spacing
                spacing: Theme.spacing

                // A Flow, not a row: at 200% zoom in a narrow window the buttons wrap onto a second
                // line instead of being cut off.
                Flow {
                    id: toolbarFlow

                    Layout.fillWidth: true
                    Layout.alignment: Qt.AlignTop
                    spacing: Theme.spacing

                    CommandButton {
                        command: commands.cmdNewConnection
                        iconGlyph: Icons.plug
                    }

                    CommandButton {
                        command: commands.cmdOpenSqlite
                        iconGlyph: Icons.folderOpen
                    }

                    CommandButton {
                        command: commands.cmdDisconnect
                        iconGlyph: Icons.unplug
                    }

                    ToolSeparator {}

                    CommandButton {
                        command: commands.cmdNewTab
                        iconGlyph: Icons.filePlus
                    }

                    // The connection of the current editor tab. Its color paints the chooser; the name
                    // is text as well. Disabled on data and migration tabs, which keep their own.
                    Row {
                        id: connectionPicker

                        visible: tabsModel.count > 0
                        spacing: Theme.spacing

                        ToolSeparator {}

                        Text {
                            id: connectionLabel

                            anchors.verticalCenter: parent.verticalCenter
                            text: qsTr("Connection")
                            font.pointSize: Theme.fontSize
                            color: Theme.fgMuted
                            Accessible.ignored: true // the combo carries the name
                        }

                        QComboBox {
                            id: connectionCombo

                            readonly property int tabConnectionRow: {
                                shell.connectionsRevision;
                                const id = editorArea.currentView?.connectionId ?? "";
                                return id === "" ? -1 : connectionsCtl.model.indexOf(id);
                            }

                            // At most a width of its own, and never wider than the toolbar line.
                            width: Math.max(Theme.controlHeight * 2, Math.min(implicitWidth, Theme.controlHeight * 12, toolbarFlow.width - connectionLabel.implicitWidth - Theme.spacing * 6))
                            accessibleName: qsTr("Connection of %1").arg(editorArea.currentView?.tabTitle ?? "")
                            // A data tab belongs to the table it was opened from, a migration tab to its project.
                            enabled: editorArea.currentData === null && editorArea.currentMigration === null && editorArea.currentStructure === null
                            disabledReason: editorArea.currentData !== null ? qsTr("The connection of a data tab cannot be changed.") : editorArea.currentStructure !== null ? qsTr("The connection of a structure tab cannot be changed.") : editorArea.currentMigration !== null ? qsTr("The connection of a migration tab cannot be changed.") : ""
                            model: connectionsCtl.model
                            textRole: "name"
                            displayText: currentIndex < 0 ? qsTr("Choose a connection") : currentText
                            currentIndex: connectionCombo.tabConnectionRow
                            tintColor: connectionTint.fill
                            tintInk: connectionTint.ink
                            onActivated: index => tabsModel.setConnection(tabsModel.currentIndex, connectionsCtl.model.get(index).connectionId)

                            ConnectionTint {
                                id: connectionTint

                                colorIndex: {
                                    shell.connectionsRevision;
                                    const row = connectionCombo.tabConnectionRow;
                                    return row >= 0 ? Number(connectionsCtl.model.get(row).colorIndex ?? -1) : -1;
                                }
                            }
                        }
                    }

                    ToolSeparator {}

                    CommandButton {
                        command: commands.cmdHistory
                        iconGlyph: Icons.history
                    }

                    CommandButton {
                        command: commands.cmdSavedShow
                        iconGlyph: Icons.bookmark
                    }

                    ToolSeparator {}

                    CommandButton {
                        command: commands.cmdSidebar
                        iconGlyph: Icons.panelLeft
                    }

                    CommandButton {
                        command: commands.cmdResults
                        iconGlyph: Icons.panelBottom
                    }

                    CommandButton {
                        command: commands.cmdResetLayout
                        iconGlyph: Icons.rotateCcw
                    }
                }

                CommandButton {
                    Layout.alignment: Qt.AlignTop
                    command: commands.cmdPalette
                    iconGlyph: Icons.command
                }
            }
        }

        QSplitView {
            Layout.fillWidth: true
            Layout.fillHeight: true
            orientation: Qt.Horizontal
            accessibleName: qsTr("Resize sidebar")

            onResized: saveLayout.restart()

            Region {
                id: sidebarRegion

                regionName: qsTr("Sidebar")
                defaultFocus: sidebar.defaultFocus
                visible: shell.sidebarVisible
                T.SplitView.preferredWidth: Number(LayoutStore.value("sidebarWidth", shell.defaultSidebarWidth))
                T.SplitView.minimumWidth: Theme.controlHeight * 6
                T.SplitView.maximumWidth: Math.max(T.SplitView.minimumWidth, shell.width * 0.6)

                // The tree on top; the History / Saved panel below it while it is open.
                QSplitView {
                    anchors.fill: parent
                    orientation: Qt.Vertical
                    accessibleName: qsTr("Resize history panel")

                    ConnectionList {
                        id: sidebar

                        T.SplitView.fillHeight: true
                        T.SplitView.minimumHeight: Theme.controlHeight * 5
                        connections: connectionsCtl
                        newShortcut: commands.cmdNewConnection.shortcutText
                        onNewRequested: CommandRegistry.trigger(commands.cmdNewConnection.commandId)
                        onOpenSqliteRequested: CommandRegistry.trigger(commands.cmdOpenSqlite.commandId)
                        onEditRequested: id => shell.openConnectionDialog(id, false)
                        onDuplicateRequested: id => connectionsCtl.duplicate(id)
                        onDeleteRequested: id => shell.askDelete(id)
                        onOpenDataRequested: object => shell.openData(object)
                        onShowStructureRequested: object => shell.openStructure(object)
                        onOpenMigrationRequested: migration => shell.openMigration(migration)
                        onMigrationSettingsRequested: scope => shell.openMigrationSettings(scope)
                        onDumpRequested: (id, database) => shell.openDump("dump", id, database)
                        onRestoreRequested: (id, database) => shell.openDump("restore", id, database)
                        dump: dumpCtl
                        migrations: migrationsCtl
                    }

                    Loader {
                        id: libraryLoader

                        active: false
                        visible: shell.libraryVisible
                        T.SplitView.preferredHeight: Math.round(sidebarRegion.height * 0.55)
                        T.SplitView.minimumHeight: Theme.controlHeight * 8

                        sourceComponent: LibraryPanel {
                            history: historyModel
                            saved: savedModel
                            connections: connectionsCtl
                            activeConnectionId: editorArea.currentView?.connectionId ?? ""
                            onCopyRequested: (sql, connectionId) => shell.insertSql(sql, connectionId, false)
                            onRunRequested: (sql, connectionId) => shell.insertSql(sql, connectionId, true)
                            onOpenSavedRequested: (sql, connectionId) => shell.openSaved(sql, connectionId)
                            onSaveCurrentRequested: shell.saveCurrentQuery()
                            onUseConnectionRequested: id => shell.useConnection(id)
                            onCloseRequested: shell.hideLibrary()
                            Keys.onEscapePressed: shell.hideLibrary()
                        }
                    }
                }
            }

            QSplitView {
                T.SplitView.fillWidth: true
                T.SplitView.minimumWidth: Theme.controlHeight * 8
                orientation: Qt.Vertical
                accessibleName: qsTr("Resize results panel")

                onResized: saveLayout.restart()

                Region {
                    id: editorRegion

                    regionName: qsTr("Editor")
                    color: Theme.bgCanvas
                    defaultFocus: editorArea.defaultFocus
                    T.SplitView.fillHeight: true
                    T.SplitView.minimumHeight: Theme.controlHeight * 4
                    Keys.onEscapePressed: event => shell.cancelOnEscape(event)

                    EditorArea {
                        id: editorArea

                        anchors.fill: parent
                        tabs: tabsModel
                        queries: queryCtl
                        connections: connectionsCtl
                        completion: completionCtl
                        exporter: exportCtl
                        migrations: migrationsCtl
                        structure: structureCtl
                        onOpenTableRequested: (object, target) => {
                            if (target === "data")
                                shell.openData(object);
                            else
                                shell.openStructure(object);
                        }
                        runCommand: commands.cmdRunStatement
                        runAllCommand: commands.cmdRunAll
                        cancelCommand: commands.cmdCancelQuery
                        explainCommand: commands.cmdExplain
                        explainAnalyzeCommand: commands.cmdExplainAnalyze
                        ai: aiCtl
                        aiCommand: commands.cmdAiChat
                        onAiSettingsRequested: (kind, connectionId) => {
                            if (kind === "connection" && connectionId !== "")
                                shell.openConnectionDialog(connectionId, false);
                            else
                                CommandRegistry.trigger(commands.cmdSettings.commandId);
                        }
                        newShortcut: commands.cmdNewTab.shortcutText
                        onNewRequested: CommandRegistry.trigger(commands.cmdNewTab.commandId)
                        onCloseRequested: row => shell.closeQuery(row)
                    }
                }

                Region {
                    id: resultsRegion

                    regionName: qsTr("Results panel")
                    color: Theme.bgCanvas
                    defaultFocus: resultsPanel.focusTarget
                    visible: shell.resultsVisible
                    Keys.onEscapePressed: event => shell.cancelOnEscape(event)
                    T.SplitView.preferredHeight: Number(LayoutStore.value("resultsHeight", shell.defaultResultsHeight))
                    T.SplitView.minimumHeight: Theme.controlHeight * 4

                    ResultsPanel {
                        id: resultsPanel

                        anchors.fill: parent
                        queries: queryCtl
                        exporter: exportCtl
                    }
                }
            }
        }

        Region {
            id: statusRegion

            readonly property bool queryShown: queryCtl.current.state !== "idle"

            Layout.fillWidth: true
            implicitHeight: statusColumn.implicitHeight + 1
            regionName: qsTr("Status bar")
            defaultFocus: statusItem

            Rectangle {
                width: parent.width
                height: 1
                color: Theme.borderDefault
            }

            ColumnLayout {
                id: statusColumn

                anchors.fill: parent
                anchors.topMargin: 1
                spacing: 0

                // The last or running query of the current tab. Its own row, so "Running… 00:03" and
                // Cancel never squeeze the connection and cursor texts (200% zoom).
                RowLayout {
                    id: queryRow

                    Layout.fillWidth: true
                    Layout.leftMargin: Theme.spacing * 2
                    Layout.rightMargin: Theme.spacing * 2
                    visible: statusRegion.queryShown
                    spacing: Theme.spacing

                    Icon {
                        text: queryCtl.current.state === "running" ? Icons.loaderCircle : queryCtl.current.state === "done" ? Icons.circleCheck : queryCtl.current.state === "failed" ? Icons.circleAlert : Icons.info
                        color: queryCtl.current.state === "failed" ? Theme.danger : Theme.fgMuted
                    }

                    Text {
                        id: queryText

                        Layout.fillWidth: true
                        text: queryCtl.current.statusText
                        font.pointSize: Theme.fontSize
                        color: Theme.fgDefault
                        wrapMode: Text.WordWrap
                    }

                    QButton {
                        id: cancelQueryButton

                        visible: queryCtl.current.running
                        text: qsTr("Cancel")
                        iconGlyph: Icons.square
                        Accessible.name: qsTr("Cancel query")
                        Accessible.description: commands.cmdCancelQuery.shortcutText
                        onClicked: CommandRegistry.trigger(commands.cmdCancelQuery.commandId)
                    }
                }

                // Focusable so keyboard and screen-reader users can read the status.
                Item {
                    id: statusItem

                    Layout.fillWidth: true
                    Layout.preferredHeight: Math.max(Theme.controlHeight, statusText.implicitHeight + Theme.spacing * 2)
                    activeFocusOnTab: true

                    Accessible.role: Accessible.StaticText
                    Accessible.name: (statusRegion.queryShown ? queryCtl.current.statusText + ". " : "") + statusText.text + (sidebar.hasCurrent ? ". " + shell.selectedSummary : "") + (shell.tabHistoryOff ? ". " + qsTr("History is off for this connection") : "") + (shell.cursorSummary !== "" ? ". " + shell.cursorSummary : "")
                    Accessible.focusable: true

                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: Theme.spacing * 2
                        anchors.rightMargin: Theme.spacing * 2
                        spacing: Theme.spacing

                        Icon {
                            text: sidebar.currentConnected ? Icons.plug : Icons.unplug
                            color: Theme.fgMuted
                        }

                        Text {
                            id: statusText

                            Layout.fillWidth: true
                            text: sidebar.currentConnected ? qsTr("Connected") : qsTr("Not connected")
                            font.pointSize: Theme.fontSize
                            color: Theme.fgDefault
                            wrapMode: Text.WordWrap
                        }

                        // The connection of the selected node.
                        Text {
                            visible: sidebar.hasCurrent
                            text: qsTr("Selected: %1").arg(sidebar.currentName)
                            font.pointSize: Theme.fontSize
                            color: Theme.fgMuted
                        }

                        ProductionBadge {
                            visible: sidebar.hasCurrent && sidebar.currentProduction
                        }

                        // The connection of the current tab does not record history: icon and words.
                        RowLayout {
                            visible: shell.tabHistoryOff
                            spacing: Theme.spacing

                            Icon {
                                text: Icons.eyeOff
                                color: Theme.fgMuted
                            }

                            Text {
                                text: qsTr("History off")
                                font.pointSize: Theme.fontSize
                                color: Theme.fgMuted
                                Accessible.ignored: true
                            }
                        }

                        // The cursor of the current editor.
                        Text {
                            // Never cut: the other status items give way first.
                            Layout.minimumWidth: implicitWidth
                            Layout.preferredWidth: implicitWidth
                            visible: shell.cursorSummary !== ""
                            text: shell.cursorSummary
                            font.pointSize: Theme.fontSize
                            color: Theme.fgDefault
                        }
                    }

                    FocusRing {
                        shown: statusItem.activeFocus
                        inset: true
                    }
                }
            }
        }
    }

    // ---- overlays ----------------------------------------------------------------------------

    // The dialogs and pickers, created on first use; the loaders are read as overlays.xLoader.
    MainOverlays {
        id: overlays

        shell: shell
    }
}
