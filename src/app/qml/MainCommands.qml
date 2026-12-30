pragma ComponentBehavior: Bound
import QtQuick
import QtQml
import Quarry.Controls

// The Commands of the application window: the shortcuts, the menu and the palette all read them
// from CommandRegistry. Split from MainWindow.qml; `shell` is the window they act on.
QtObject {
    required property Item shell

    // The window's parts the commands read, under the names they have in MainWindow.
    readonly property var editorArea: shell.editorArea
    readonly property var queryCtl: shell.queries
    readonly property var connectionsCtl: shell.connections
    readonly property var exportCtl: shell.exporter
    readonly property var sidebar: shell.sidebar
    readonly property var tabsModel: shell.editorTabs
    readonly property var paletteLoader: shell.paletteLoader
    readonly property var settingsLoader: shell.settingsLoader
    readonly property var aboutLoader: shell.aboutLoader
    readonly property var updateLoader: shell.updateLoader
    readonly property var pickerLoader: shell.pickerLoader
    readonly property var sqlPickerLoader: shell.sqlPickerLoader
    readonly property var dataPickerLoader: shell.dataPickerLoader
    readonly property var modConsoleLoader: shell.modConsoleLoader

    // What MainWindow registers in CommandRegistry: every command below (tst_mainwindow checks it).
    readonly property list<Command> all: [cmdPalette, cmdSettings, cmdCheckUpdates, cmdAbout, cmdNewConnection, cmdOpenSqlite, cmdOpenDataFile, cmdImportConnections, cmdEditConnection, cmdDuplicateConnection, cmdDeleteConnection, cmdDisconnect, cmdReconnect, cmdReconnectTab, cmdServerSessions, cmdSidebar, cmdResults, cmdResetLayout, cmdSplitRight, cmdSplitDown, cmdClosePane, cmdZoomIn, cmdZoomOut, cmdZoomReset, cmdFocusSidebar, cmdFocusEditor, cmdFocusResults, cmdFocusTreeSearch, cmdNextRegion, cmdPreviousRegion, cmdNewTab, cmdOpenSqlFile, cmdSaveTab, cmdRenameTab, cmdMoveTabLeft, cmdMoveTabRight, cmdCloseTab, cmdNextTab, cmdPreviousTab, cmdRunStatement, cmdRunNewTab, cmdRunAll, cmdExplain, cmdExplainAnalyze, cmdCancelQuery, cmdManualTransactions, cmdCommit, cmdRollback, cmdSuggest, cmdFind, cmdFormatSql, cmdAiChat, cmdRefreshMetadata, cmdOpenData, cmdInsertRow, cmdDuplicateRow, cmdDeleteRows, cmdSetNull, cmdUndo, cmdRedo, cmdPreview, cmdApply, cmdDiscard, cmdRefresh, cmdToggleRecord, cmdGoToRelated, cmdSortByColumn, cmdShowStructure, cmdShowDiagram, cmdNewTable, cmdEditTable, cmdHistory, cmdSavedShow, cmdSaveQuery, cmdClearHistory, cmdExport, cmdModsConsole]

    readonly property Command cmdPalette: Command {
        commandId: "palette.open"
        category: qsTr("General")
        title: qsTr("Command palette")
        shortcut: "Ctrl+K"
        alternateShortcut: "Ctrl+Shift+P"
        trackRecent: false // opening the palette must not push itself to the top of it
        onTriggered: shell.showOverlay(paletteLoader)
    }

    readonly property Command cmdSettings: Command {
        commandId: "settings.open"
        category: qsTr("General")
        title: qsTr("Settings")
        shortcut: "Ctrl+,"
        onTriggered: shell.showOverlay(settingsLoader)
    }

    // No shortcut: it is rare, and F1 is not taken by any command yet but belongs to a future help.
    readonly property Command cmdAbout: Command {
        commandId: "about.open"
        category: qsTr("General")
        title: qsTr("About Quarry")
        onTriggered: shell.showOverlay(aboutLoader)
    }

    readonly property Command cmdCheckUpdates: Command {
        commandId: "update.check"
        category: qsTr("General")
        title: qsTr("Check for updates")
        enabled: UpdateChecker.state !== UpdateChecker.Checking && UpdateChecker.state !== UpdateChecker.Downloading
        onTriggered: {
            UpdateChecker.check(false);
            shell.showOverlay(updateLoader);
        }
    }

    readonly property Command cmdNewConnection: Command {
        commandId: "connection.new"
        category: qsTr("Connection")
        title: qsTr("New connection")
        shortcut: "Ctrl+Shift+N"
        onTriggered: shell.openConnectionDialog("", false)
    }

    readonly property Command cmdOpenSqlite: Command {
        commandId: "connection.openSqlite"
        category: qsTr("Connection")
        title: qsTr("Open SQLite file")
        shortcut: "Ctrl+O"
        onTriggered: shell.showOverlay(pickerLoader)
    }

    // Not "data.*": that prefix is for what acts on the rows of a data tab.
    readonly property Command cmdOpenDataFile: Command {
        commandId: "connection.openDataFile"
        category: qsTr("Connection")
        title: qsTr("Open data file…")
        onTriggered: shell.showOverlay(dataPickerLoader)
    }

    readonly property Command cmdImportConnections: Command {
        commandId: "connection.import"
        category: qsTr("Connection")
        title: qsTr("Import connections…")
        onTriggered: shell.importConnections()
    }

    readonly property Command cmdEditConnection: Command {
        commandId: "connection.edit"
        category: qsTr("Connection")
        title: qsTr("Edit connection")
        enabled: sidebar.hasCurrent
        onTriggered: shell.openConnectionDialog(sidebar.currentId, false)
    }

    readonly property Command cmdDuplicateConnection: Command {
        commandId: "connection.duplicate"
        category: qsTr("Connection")
        title: qsTr("Duplicate connection")
        enabled: sidebar.hasCurrent
        onTriggered: connectionsCtl.duplicate(sidebar.currentId)
    }

    readonly property Command cmdDeleteConnection: Command {
        commandId: "connection.delete"
        category: qsTr("Connection")
        title: qsTr("Delete connection")
        enabled: sidebar.hasCurrent
        onTriggered: shell.askDelete(sidebar.currentId)
    }

    readonly property Command cmdReconnect: Command {
        commandId: "connection.reconnect"
        category: qsTr("Connection")
        title: qsTr("Reconnect")
        enabled: sidebar.hasCurrent
        onTriggered: shell.reconnect(sidebar.currentId)
    }

    readonly property Command cmdReconnectTab: Command {
        commandId: "connection.reconnectTab"
        category: qsTr("Connection")
        title: qsTr("Reconnect the tab's connection")
        enabled: editorArea.currentTabId !== ""
        onTriggered: shell.reconnect(shell.editorTabs.connectionIdOf(shell.editorTabs.currentIndex))
    }

    readonly property Command cmdDisconnect: Command {
        commandId: "connection.disconnect"
        category: qsTr("Connection")
        title: qsTr("Disconnect")
        enabled: sidebar.currentConnected
        onTriggered: connectionsCtl.tree.disconnectConnection(sidebar.currentId)
    }

    readonly property Command cmdServerSessions: Command {
        commandId: "connection.sessions"
        category: qsTr("Connection")
        title: qsTr("Server sessions…")
        enabled: sidebar.currentConnected && shell.serverSessions.available(sidebar.currentId)
        onTriggered: shell.openSessions(sidebar.currentId)
    }

    readonly property Command cmdSidebar: Command {
        commandId: "view.toggleSidebar"
        category: qsTr("View")
        title: qsTr("Toggle sidebar")
        shortcut: "Ctrl+B"
        checkable: true
        checked: shell.sidebarVisible
        onTriggered: shell.toggleSidebar()
    }

    readonly property Command cmdResults: Command {
        commandId: "view.toggleResults"
        category: qsTr("View")
        title: qsTr("Toggle results panel")
        shortcut: "Ctrl+J"
        checkable: true
        checked: shell.resultsVisible
        onTriggered: shell.toggleResults()
    }

    readonly property Command cmdResetLayout: Command {
        commandId: "view.resetLayout"
        category: qsTr("View")
        title: qsTr("Reset layout")
        onTriggered: shell.resetLayout()
    }

    readonly property Command cmdZoomIn: Command {
        commandId: "view.zoomIn"
        category: qsTr("View")
        title: qsTr("Zoom in")
        shortcut: "Ctrl+="
        alternateShortcut: "Ctrl++"
        onTriggered: Theme.zoomIn()
    }

    readonly property Command cmdZoomOut: Command {
        commandId: "view.zoomOut"
        category: qsTr("View")
        title: qsTr("Zoom out")
        shortcut: "Ctrl+-"
        onTriggered: Theme.zoomOut()
    }

    readonly property Command cmdZoomReset: Command {
        commandId: "view.zoomReset"
        category: qsTr("View")
        title: qsTr("Reset zoom")
        shortcut: "Ctrl+0"
        onTriggered: Theme.resetZoom()
    }

    readonly property Command cmdFocusSidebar: Command {
        commandId: "focus.sidebar"
        category: qsTr("Navigate")
        title: qsTr("Go to sidebar")
        shortcut: "Ctrl+1"
        onTriggered: shell.focusRegion(0)
    }

    // Always enabled (the palette lists a disabled command but does not run it): without a tree it
    // lands on the sidebar's first control. Ctrl+Shift+F stays free for "Format SQL" (UX.md).
    readonly property Command cmdFocusTreeSearch: Command {
        commandId: "tree.focusFilter"
        category: qsTr("Navigate")
        title: qsTr("Search the tree")
        shortcut: "Ctrl+Shift+B"
        onTriggered: {
            shell.sidebarVisible = true;
            sidebar.focusFilter();
        }
    }

    readonly property Command cmdFocusEditor: Command {
        commandId: "focus.editor"
        category: qsTr("Navigate")
        title: qsTr("Go to editor")
        shortcut: "Ctrl+2"
        onTriggered: shell.focusRegion(1)
    }

    readonly property Command cmdFocusResults: Command {
        commandId: "focus.results"
        category: qsTr("Navigate")
        title: qsTr("Go to results")
        shortcut: "Ctrl+3"
        onTriggered: shell.focusRegion(2)
    }

    readonly property Command cmdNextRegion: Command {
        commandId: "focus.nextRegion"
        category: qsTr("Navigate")
        title: qsTr("Next region")
        shortcut: "F6"
        onTriggered: shell.cycleRegion(1)
    }

    readonly property Command cmdPreviousRegion: Command {
        commandId: "focus.previousRegion"
        category: qsTr("Navigate")
        title: qsTr("Previous region")
        shortcut: "Shift+F6"
        onTriggered: shell.cycleRegion(-1)
    }

    readonly property Command cmdNewTab: Command {
        commandId: "editor.newTab"
        category: qsTr("Editor")
        title: qsTr("New query")
        shortcut: "Ctrl+T"
        onTriggered: shell.openQuery()
    }

    readonly property Command cmdOpenSqlFile: Command {
        commandId: "editor.openSqlFile"
        category: qsTr("Editor")
        title: qsTr("Open SQL file")
        shortcut: "Ctrl+Shift+T"
        onTriggered: shell.showOverlay(sqlPickerLoader)
    }

    // Ctrl+S belongs to this one, or to "Save changes" on a data tab: never to both.
    readonly property Command cmdSaveTab: Command {
        commandId: "editor.save"
        category: qsTr("Editor")
        title: qsTr("Save query to file")
        shortcut: editorArea.currentData === null ? "Ctrl+S" : ""
        enabled: editorArea.currentEditor !== null
        onTriggered: shell.saveTab(tabsModel.currentIndex)
    }

    readonly property Command cmdRenameTab: Command {
        commandId: "editor.renameTab"
        category: qsTr("Editor")
        title: qsTr("Rename query")
        enabled: editorArea.currentEditor !== null
        onTriggered: editorArea.renameCurrentTab()
    }

    readonly property Command cmdMoveTabLeft: Command {
        commandId: "editor.moveTabLeft"
        category: qsTr("Editor")
        title: qsTr("Move tab left")
        shortcut: "Ctrl+Shift+PgUp"
        enabled: tabsModel.currentIndex > 0
        onTriggered: shell.moveCurrentTab(-1)
    }

    readonly property Command cmdMoveTabRight: Command {
        commandId: "editor.moveTabRight"
        category: qsTr("Editor")
        title: qsTr("Move tab right")
        shortcut: "Ctrl+Shift+PgDown"
        enabled: tabsModel.currentIndex >= 0 && tabsModel.currentIndex < tabsModel.count - 1
        onTriggered: shell.moveCurrentTab(1)
    }

    readonly property Command cmdCloseTab: Command {
        commandId: "editor.closeTab"
        category: qsTr("Editor")
        title: qsTr("Close query")
        shortcut: "Ctrl+W"
        onTriggered: shell.closeQuery(tabsModel.currentIndex)
    }

    readonly property Command cmdNextTab: Command {
        commandId: "editor.nextTab"
        category: qsTr("Editor")
        title: qsTr("Next query")
        shortcut: "Ctrl+Tab"
        onTriggered: shell.cycleQuery(1)
    }

    readonly property Command cmdPreviousTab: Command {
        commandId: "editor.previousTab"
        category: qsTr("Editor")
        title: qsTr("Previous query")
        shortcut: "Ctrl+Shift+Tab"
        // Keyboards report Shift+Tab as Backtab.
        alternateShortcut: "Ctrl+Shift+Backtab"
        onTriggered: shell.cycleQuery(-1)
    }

    readonly property Command cmdSplitRight: Command {
        commandId: "view.splitRight"
        category: qsTr("View")
        title: qsTr("Split view to the right")
        enabled: editorArea.tabs.count > editorArea.panes.shownIds.length && editorArea.panes.shownIds.length < editorArea.panes.maxPanes
        onTriggered: editorArea.splitActivePane("right")
    }

    readonly property Command cmdSplitDown: Command {
        commandId: "view.splitDown"
        category: qsTr("View")
        title: qsTr("Split view downwards")
        enabled: cmdSplitRight.enabled
        onTriggered: editorArea.splitActivePane("bottom")
    }

    readonly property Command cmdClosePane: Command {
        commandId: "view.closePane"
        category: qsTr("View")
        title: qsTr("Close pane")
        enabled: editorArea.panes.tree !== null
        onTriggered: editorArea.closePane()
    }

    readonly property Command cmdRunStatement: Command {
        commandId: "editor.runStatement"
        category: qsTr("Editor")
        title: qsTr("Run current statement")
        enabled: editorArea.currentData === null && editorArea.currentMigration === null && editorArea.currentStructure === null
        shortcut: "Ctrl+Enter"
        // The main Enter key is Return; Enter is the keypad's.
        alternateShortcut: "Ctrl+Return"
        onTriggered: shell.runQuery(false)
    }

    readonly property Command cmdRunNewTab: Command {
        commandId: "editor.runStatementNewTab"
        category: qsTr("Editor")
        title: qsTr("Run current statement in a new tab")
        enabled: cmdRunStatement.enabled
        shortcut: "Ctrl+Alt+Enter"
        alternateShortcut: "Ctrl+Alt+Return"
        onTriggered: shell.runQuery(false, true)
    }

    readonly property Command cmdRunAll: Command {
        commandId: "editor.runAll"
        category: qsTr("Editor")
        title: qsTr("Run all statements")
        enabled: editorArea.currentData === null && editorArea.currentMigration === null && editorArea.currentStructure === null
        shortcut: "Ctrl+Shift+Enter"
        alternateShortcut: "Ctrl+Shift+Return"
        onTriggered: shell.runQuery(true)
    }

    readonly property Command cmdExplain: Command {
        commandId: "editor.explain"
        category: qsTr("Editor")
        title: qsTr("Explain current statement")
        enabled: editorArea.currentEditor !== null && shell.explainAvailable
        shortcut: "Ctrl+E"
        onTriggered: shell.explainQuery(false)
    }

    // Ctrl+Shift+E is Export, and Ctrl+Alt+E is AltGr+E (the euro sign) on many keyboards.
    readonly property Command cmdExplainAnalyze: Command {
        commandId: "editor.explainAnalyze"
        category: qsTr("Editor")
        title: qsTr("Explain analyze current statement")
        enabled: editorArea.currentEditor !== null && shell.explainAvailable
        shortcut: "Ctrl+Shift+A"
        onTriggered: shell.explainQuery(true)
    }

    readonly property Command cmdCancelQuery: Command {
        commandId: "query.cancel"
        category: qsTr("Editor")
        title: qsTr("Cancel query")
        shortcut: "Ctrl+."
        enabled: queryCtl.current.running
        onTriggered: queryCtl.cancelCurrent()
    }

    // H24: per-tab manual transactions. Query tabs only; the data tabs save in their own one.
    readonly property Command cmdManualTransactions: Command {
        commandId: "query.manualTransactions"
        category: qsTr("Editor")
        title: qsTr("Manual transactions")
        checkable: true
        checked: queryCtl.current.manualTransaction
        enabled: editorArea.currentEditor !== null && !queryCtl.current.running
        onTriggered: shell.toggleManualTransactions()
    }

    readonly property Command cmdCommit: Command {
        commandId: "query.commit"
        category: qsTr("Editor")
        title: qsTr("Commit transaction")
        enabled: editorArea.currentEditor !== null && queryCtl.current.transactionOpen && !queryCtl.current.running
        onTriggered: queryCtl.commitTransaction(editorArea.currentTabId)
    }

    readonly property Command cmdRollback: Command {
        commandId: "query.rollback"
        category: qsTr("Editor")
        title: qsTr("Roll back transaction")
        enabled: editorArea.currentEditor !== null && queryCtl.current.transactionOpen && !queryCtl.current.running
        onTriggered: queryCtl.rollbackTransaction(editorArea.currentTabId)
    }


    // H13: the AI assistant of the current query tab, to the right of its editor. Closed at startup.
    readonly property Command cmdAiChat: Command {
        commandId: "ai.toggleChat"
        category: qsTr("Editor")
        title: qsTr("Toggle AI assistant")
        shortcut: "Ctrl+Shift+I"
        checkable: true
        checked: editorArea.aiPanelVisible
        enabled: editorArea.currentEditor !== null
        onTriggered: editorArea.toggleChat()
    }

    readonly property Command cmdSuggest: Command {
        commandId: "editor.suggest"
        category: qsTr("Editor")
        title: qsTr("Show suggestions")
        // Not in the results grid (Ctrl+Space selects a column there) nor in the sidebar.
        enabled: editorArea.currentData === null && editorArea.currentMigration === null && editorArea.currentStructure === null && [1, -1].includes(shell.regionOf(shell.Window.activeFocusItem))
        // Cmd+Space belongs to Spotlight on macOS: there it is Control+Space.
        shortcut: Qt.platform.os === "osx" ? "Meta+Space" : "Ctrl+Space"
        onTriggered: shell.showSuggestions()
    }

    // Find and format only make sense with the focus in the editor (Ctrl+F and Ctrl+Shift+F mean
    // other things in the grid and the tree).
    readonly property bool editorFocused: editorArea.currentData === null && editorArea.currentMigration === null && editorArea.currentStructure === null && [1, -1].includes(shell.regionOf(shell.Window.activeFocusItem))

    readonly property Command cmdFind: Command {
        commandId: "editor.find"
        category: qsTr("Editor")
        title: qsTr("Find")
        enabled: editorFocused
        shortcut: "Ctrl+F"
        onTriggered: shell.findInEditor()
    }

    readonly property Command cmdFormatSql: Command {
        commandId: "editor.formatSql"
        category: qsTr("Editor")
        title: qsTr("Format SQL")
        enabled: editorFocused
        shortcut: "Ctrl+Shift+F"
        onTriggered: shell.formatEditorSql()
    }

    readonly property Command cmdRefreshMetadata: Command {
        commandId: "connection.refreshMetadata"
        category: qsTr("Connection")
        title: qsTr("Refresh metadata")
        enabled: editorArea.currentView !== null && editorArea.currentView.connectionId !== ""
        onTriggered: shell.refreshMetadata()
    }

    // ---- history and saved queries (H4) ------------------------------------------------------

    readonly property Command cmdHistory: Command {
        commandId: "history.show"
        category: qsTr("History")
        title: qsTr("Show history")
        shortcut: "Ctrl+Shift+H"
        onTriggered: shell.toggleLibrary(0)
    }

    readonly property Command cmdSavedShow: Command {
        commandId: "saved.show"
        category: qsTr("History")
        title: qsTr("Show saved queries")
        shortcut: "Ctrl+Shift+L"
        onTriggered: shell.toggleLibrary(1)
    }

    readonly property Command cmdSaveQuery: Command {
        commandId: "saved.saveCurrent"
        category: qsTr("History")
        title: qsTr("Save current query")
        shortcut: "Ctrl+Shift+S"
        enabled: editorArea.currentEditor !== null
        onTriggered: shell.saveCurrentQuery()
    }

    readonly property Command cmdClearHistory: Command {
        commandId: "history.clear"
        category: qsTr("History")
        title: qsTr("Clear history")
        onTriggered: shell.askClearHistory()
    }

    // ---- export (H5) -------------------------------------------------------------------------

    readonly property Command cmdExport: Command {
        commandId: "export.open"
        category: qsTr("Export")
        title: qsTr("Export…")
        shortcut: "Ctrl+Shift+E"
        enabled: exportCtl.info.available && !exportCtl.busy
        onTriggered: shell.openExport()
    }

    // ---- mods (H23) --------------------------------------------------------------------------

    readonly property Command cmdModsConsole: Command {
        commandId: "mods.openConsole"
        category: qsTr("Mods")
        title: qsTr("Open console")
        onTriggered: shell.showOverlay(modConsoleLoader)
    }

    // ---- data tabs (H2) ----------------------------------------------------------------------

    readonly property Command cmdOpenData: Command {
        commandId: "data.open"
        category: qsTr("Data")
        title: qsTr("Open data")
        enabled: sidebar.currentObject.openable
        onTriggered: shell.openData(sidebar.currentObject)
    }

    readonly property Command cmdInsertRow: Command {
        commandId: "data.insertRow"
        category: qsTr("Data")
        title: qsTr("Insert row")
        shortcut: "Ctrl+I"
        alternateShortcut: "Alt+Ins"
        enabled: shell.dataEditable && !shell.currentEdits.cellEditing
        onTriggered: editorArea.currentData?.grid.insertRow()
    }

    // Ctrl+Shift+D is Preview SQL; plain Ctrl+D is free. A row has to be there to copy.
    readonly property Command cmdDuplicateRow: Command {
        commandId: "data.duplicateRow"
        category: qsTr("Data")
        title: qsTr("Duplicate row")
        shortcut: "Ctrl+D"
        enabled: shell.dataEditable && !shell.currentEdits.cellEditing && (editorArea.currentData?.grid.rowCount ?? 0) > 0
        onTriggered: editorArea.currentData?.grid.duplicateRow()
    }

    readonly property Command cmdDeleteRows: Command {
        commandId: "data.deleteRows"
        category: qsTr("Data")
        title: qsTr("Delete selected rows")
        shortcut: "Ctrl+Delete"
        enabled: shell.dataEditable && !shell.currentEdits.cellEditing
        onTriggered: editorArea.currentData?.grid.deleteSelected()
    }

    readonly property Command cmdSetNull: Command {
        commandId: "data.setNull"
        category: qsTr("Data")
        title: qsTr("Set to NULL")
        shortcut: "Ctrl+Shift+Backspace"
        enabled: shell.dataEditable && !shell.currentEdits.cellEditing
        onTriggered: editorArea.currentData?.grid.setNull()
    }

    readonly property Command cmdUndo: Command {
        commandId: "data.undo"
        category: qsTr("Data")
        title: qsTr("Undo change")
        shortcut: "Ctrl+Z"
        // While a cell is being edited, Ctrl+Z belongs to its text.
        enabled: shell.dataEditable && shell.currentEdits.canUndo && !shell.currentEdits.cellEditing
        onTriggered: editorArea.currentData?.grid.undo()
    }

    readonly property Command cmdRedo: Command {
        commandId: "data.redo"
        category: qsTr("Data")
        title: qsTr("Redo change")
        shortcut: "Ctrl+Shift+Z"
        alternateShortcut: "Ctrl+Y"
        enabled: shell.dataEditable && shell.currentEdits.canRedo && !shell.currentEdits.cellEditing
        onTriggered: editorArea.currentData?.grid.redo()
    }

    readonly property Command cmdPreview: Command {
        commandId: "data.preview"
        category: qsTr("Data")
        title: qsTr("Preview SQL")
        shortcut: "Ctrl+Shift+D"
        enabled: shell.dataPending
        onTriggered: shell.previewChanges()
    }

    readonly property Command cmdApply: Command {
        commandId: "data.apply"
        category: qsTr("Data")
        title: qsTr("Save changes")
        shortcut: editorArea.currentData !== null ? "Ctrl+S" : ""
        enabled: shell.dataPending
        onTriggered: shell.applyChanges()
    }

    readonly property Command cmdDiscard: Command {
        commandId: "data.discard"
        category: qsTr("Data")
        title: qsTr("Cancel changes")
        enabled: shell.dataPending
        onTriggered: shell.askDiscard("discard", tabsModel.idOf(tabsModel.currentIndex))
    }

    readonly property Command cmdRefresh: Command {
        commandId: "data.refresh"
        category: qsTr("Data")
        title: qsTr("Refresh data")
        shortcut: "F5"
        enabled: editorArea.currentData !== null && !queryCtl.current.running && !shell.currentEdits.saving
        onTriggered: shell.askDiscard("refresh", tabsModel.idOf(tabsModel.currentIndex))
    }

    // ---- record view, sort by the header, foreign keys and structure (H11 phases 2 to 4) ----

    // Ctrl+Shift+O: "O" for order (Ctrl+O is Open SQLite).
    readonly property Command cmdSortByColumn: Command {
        commandId: "data.sortByCurrentColumn"
        category: qsTr("Data")
        title: qsTr("Sort by current column")
        shortcut: "Ctrl+Shift+O"
        enabled: (editorArea.currentData?.canSortByColumn ?? false) && !shell.currentEdits.cellEditing
        onTriggered: editorArea.currentData?.sortCurrentColumn()
    }

    // Ctrl+Shift+R: "R" for record.
    readonly property Command cmdToggleRecord: Command {
        commandId: "data.toggleRecord"
        category: qsTr("Data")
        title: qsTr("Toggle record view")
        shortcut: "Ctrl+Shift+R"
        checkable: true
        checked: editorArea.currentData?.recordOpen ?? false
        enabled: editorArea.currentData !== null
        onTriggered: editorArea.currentData?.toggleRecord()
    }

    readonly property Command cmdGoToRelated: Command {
        commandId: "data.goToRelated"
        category: qsTr("Data")
        title: qsTr("Go to related row")
        shortcut: "Ctrl+Shift+G"
        enabled: (editorArea.currentData?.canGoToRelated ?? false) && !shell.currentEdits.cellEditing
        onTriggered: editorArea.currentData?.goToRelated()
    }

    // Ctrl+Shift+U: free. Enter on a table opens its data, so the structure has its own key.
    readonly property Command cmdShowStructure: Command {
        commandId: "table.showStructure"
        category: qsTr("Data")
        title: qsTr("Show structure")
        shortcut: "Ctrl+Shift+U"
        enabled: shell.structureTarget.openable === true || shell.structureTarget.hasDdl === true
        onTriggered: shell.openStructure(shell.structureTarget)
    }

    // H31: from the menu, the palette, the tree and the structure tab; no keys of their own.
    readonly property Command cmdNewTable: Command {
        commandId: "table.create"
        category: qsTr("Data")
        title: qsTr("New table…")
        enabled: shell.newTableScope !== null
        disabledReason: qsTr("Select a database, schema or table of an open SQLite or PostgreSQL connection.")
        onTriggered: shell.openNewTable(shell.newTableScope)
    }

    readonly property Command cmdEditTable: Command {
        commandId: "table.edit"
        category: qsTr("Data")
        title: qsTr("Edit table…")
        enabled: shell.editableTable !== null
        disabledReason: qsTr("Select a table of an open SQLite or PostgreSQL connection.")
        onTriggered: shell.openTableEditor(shell.editableTable)
    }

    // H29: no key of its own (the palette and the Data menu reach it); Ctrl+Shift+E stays free.
    readonly property Command cmdShowDiagram: Command {
        commandId: "table.showDiagram"
        category: qsTr("Data")
        title: qsTr("Show ER diagram")
        enabled: shell.diagramScope.length > 0
        onTriggered: shell.openDiagram()
    }
}
