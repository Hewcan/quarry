pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Quarry.Controls

// The layout of the application window: menu bar, toolbar, sidebar | (editor / results) and the
// status bar, with the library panel. Split from MainWindow.qml; `shell` is the window it belongs to.
ColumnLayout {
    id: content

    // The MainWindow this part belongs to.
    required property Item shell

    readonly property alias aiButton: aiButton
    readonly property alias assistant: chatLoader
    readonly property alias connectionCombo: connectionCombo
    readonly property alias editorArea: editorArea
    readonly property alias editorRegion: editorRegion
    readonly property alias libraryLoader: libraryLoader
    readonly property alias menuBar: menuBar
    readonly property alias resultsPanel: resultsPanel
    readonly property alias resultsRegion: resultsRegion
    readonly property alias sidebar: sidebar
    readonly property alias sidebarRegion: sidebarRegion
    readonly property alias statusItem: statusItem
    readonly property alias statusRegion: statusRegion
    readonly property alias toolbarArea: toolbarArea

    anchors.fill: parent
    spacing: 0

    AppMenuBar {
        id: menuBar

        Layout.fillWidth: true
    }

    LayoutErrorBanner {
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
                    command: shell.commands.cmdNewConnection
                    iconGlyph: Icons.plug
                }

                CommandButton {
                    command: shell.commands.cmdOpenSqlite
                    iconGlyph: Icons.folderOpen
                }

                CommandButton {
                    command: shell.commands.cmdDisconnect
                    iconGlyph: Icons.unplug
                }

                ToolSeparator {}

                CommandButton {
                    command: shell.commands.cmdNewTab
                    iconGlyph: Icons.filePlus
                }

                CommandButton {
                    command: shell.commands.cmdOpenSqlFile
                    iconGlyph: Icons.fileCode
                }

                ToolSeparator {}

                CommandButton {
                    id: aiButton

                    command: shell.commands.cmdAiChat
                    iconGlyph: Icons.sparkles
                    // The button's own checkable too: Qt reports that one to screen readers.
                    checkable: true

                    Binding {
                        target: aiButton
                        property: "checked"
                        value: aiButton.command.checked
                    }
                }

                // The connection of the current editor tab. Its color paints the chooser; the name
                // is text as well. Disabled on data and migration tabs, which keep their own.
                Row {
                    id: connectionPicker

                    visible: shell.editorTabs.count > 0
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
                            return id === "" ? -1 : shell.connections.model.indexOf(id);
                        }

                        // At most a width of its own, and never wider than the toolbar line.
                        width: Math.max(Theme.controlHeight * 2, Math.min(implicitWidth, Theme.controlHeight * 12, toolbarFlow.width - connectionLabel.implicitWidth - Theme.spacing * 6))
                        accessibleName: qsTr("Connection of %1").arg(editorArea.currentView?.tabTitle ?? "")
                        // A data tab belongs to the table it was opened from, a migration tab to its project.
                        enabled: editorArea.currentData === null && editorArea.currentMigration === null && editorArea.currentStructure === null
                        disabledReason: editorArea.currentData !== null ? qsTr("The connection of a data tab cannot be changed.") : editorArea.currentStructure !== null ? qsTr("The connection of a structure tab cannot be changed.") : editorArea.currentMigration !== null ? qsTr("The connection of a migration tab cannot be changed.") : ""
                        model: shell.connections.model
                        textRole: "name"
                        displayText: currentIndex < 0 ? qsTr("Choose a connection") : currentText
                        currentIndex: connectionCombo.tabConnectionRow
                        tintColor: connectionTint.fill
                        tintInk: connectionTint.ink
                        onActivated: index => shell.editorTabs.setConnection(shell.editorTabs.currentIndex, shell.connections.model.get(index).connectionId)

                        ConnectionTint {
                            id: connectionTint

                            colorIndex: {
                                shell.connectionsRevision;
                                const row = connectionCombo.tabConnectionRow;
                                return row >= 0 ? Number(shell.connections.model.get(row).colorIndex ?? -1) : -1;
                            }
                        }
                    }
                }

                // The database of the current query tab, on engines that can switch.
                Row {
                    id: databasePicker

                    readonly property var editor: editorArea.currentEditor
                    readonly property string connectionId: editor?.connectionId ?? ""
                    // Bumped when a plugin finishes loading.
                    property int providerRevision: 0
                    property var names: []
                    property string chosen: ""
                    readonly property bool transactionOpen: editorArea.queries.current.transactionOpen

                    readonly property bool connected: connectionId !== "" && shell.connections.tree.connectedIds.includes(connectionId)

                    function refresh() {
                        chosen = editor ? shell.editorTabs.databaseOf(shell.editorTabs.currentIndex) : "";
                    }

                    // A connection with one database: its query tabs have it chosen.
                    function pickOnly() {
                        if (editor && names.length === 1 && chosen === "" && !transactionOpen)
                            shell.editorTabs.setDatabase(shell.editorTabs.currentIndex, names[0]);
                    }

                    // Only for an open connection: showing a tab never connects.
                    function list() {
                        if (connected)
                            shell.connections.tree.requestDatabases(connectionId);
                    }

                    onEditorChanged: {
                        refresh();
                        pickOnly();
                    }
                    onConnectionIdChanged: {
                        names = [];
                        refresh();
                        list();
                    }
                    onConnectedChanged: list()

                    visible: {
                        providerRevision;
                        shell.connectionsRevision;
                        shell.connections.tree.connectedIds;
                        return connectionId !== "" && shell.connections.tree.canSwitchDatabase(connectionId);
                    }
                    spacing: Theme.spacing

                    Connections {
                        target: shell.connections

                        function onProviderLoaded() {
                            databasePicker.providerRevision++;
                        }
                    }

                    Connections {
                        target: shell.connections.tree

                        function onDatabasesListed(id, databases) {
                            if (id !== databasePicker.connectionId)
                                return;
                            databasePicker.names = databases;
                            databasePicker.pickOnly();
                        }
                    }

                    Connections {
                        target: shell.editorTabs

                        function onDataChanged() {
                            databasePicker.refresh();
                        }
                    }

                    ToolSeparator {}

                    Text {
                        id: databaseLabel

                        anchors.verticalCenter: parent.verticalCenter
                        text: qsTr("Database")
                        font.pointSize: Theme.fontSize
                        color: Theme.fgMuted
                        Accessible.ignored: true // the combo carries the name
                    }

                    QComboBox {
                        id: databaseCombo

                        // The first entry is the connection's own; the chosen one is listed even
                        // before the server answered.
                        readonly property var entries: {
                            const own = [qsTr("Connection default")];
                            const chosen = databasePicker.chosen;
                            const names = databasePicker.names;
                            return own.concat(chosen !== "" && !names.includes(chosen) ? [chosen] : [], names);
                        }

                        width: Math.max(Theme.controlHeight * 2, Math.min(implicitWidth, Theme.controlHeight * 10, toolbarFlow.width - databaseLabel.implicitWidth - Theme.spacing * 6))
                        accessibleName: qsTr("Database of %1").arg(databasePicker.editor?.tabTitle ?? "")
                        enabled: !databasePicker.transactionOpen
                        disabledReason: databasePicker.transactionOpen ? qsTr("Commit or roll back before changing the database.") : ""
                        model: entries
                        currentIndex: databasePicker.chosen === "" ? 0 : entries.indexOf(databasePicker.chosen)
                        // Painted like the connection chooser beside it.
                        tintColor: connectionTint.fill
                        tintInk: connectionTint.ink
                        onActivated: index => shell.editorTabs.setDatabase(shell.editorTabs.currentIndex, index === 0 ? "" : entries[index])

                        Connections {
                            target: databaseCombo.popup

                            function onAboutToShow() {
                                shell.connections.tree.requestDatabases(databasePicker.connectionId);
                            }
                        }
                    }
                }

                ToolSeparator {}

                CommandButton {
                    command: shell.commands.cmdHistory
                    iconGlyph: Icons.history
                }

                CommandButton {
                    command: shell.commands.cmdSavedShow
                    iconGlyph: Icons.bookmark
                }

                ToolSeparator {}

                CommandButton {
                    command: shell.commands.cmdSidebar
                    iconGlyph: Icons.panelLeft
                }

                CommandButton {
                    command: shell.commands.cmdResults
                    iconGlyph: Icons.panelBottom
                }

                CommandButton {
                    command: shell.commands.cmdResetLayout
                    iconGlyph: Icons.rotateCcw
                }
            }

            CommandButton {
                Layout.alignment: Qt.AlignTop
                command: shell.commands.cmdPalette
                iconGlyph: Icons.command
            }
        }
    }

    QSplitView {
        Layout.fillWidth: true
        Layout.fillHeight: true
        orientation: Qt.Horizontal
        accessibleName: qsTr("Resize sidebar")

        onResized: shell.saveLayout.restart()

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
                    connections: shell.connections
                    newShortcut: shell.commands.cmdNewConnection.shortcutText
                    onNewRequested: CommandRegistry.trigger(shell.commands.cmdNewConnection.commandId)
                    onOpenSqliteRequested: CommandRegistry.trigger(shell.commands.cmdOpenSqlite.commandId)
                    onEditRequested: id => shell.openConnectionDialog(id, false)
                    onReconnectRequested: id => shell.reconnect(id)
                    onDuplicateRequested: id => shell.connections.duplicate(id)
                    onDeleteRequested: id => shell.askDelete(id)
                    onOpenDataRequested: object => shell.openData(object)
                    onShowStructureRequested: object => shell.openStructure(object)
                    onEditTableRequested: object => shell.openTableEditor(object)
                    onNewTableRequested: scope => shell.openNewTable(scope)
                    onOpenMigrationRequested: migration => shell.openMigration(migration)
                    onMigrationSettingsRequested: scope => shell.openMigrationSettings(scope)
                    onDumpRequested: (id, database) => shell.openDump("dump", id, database)
                    onRestoreRequested: (id, database) => shell.openDump("restore", id, database)
                    dump: shell.dumper
                    onSessionsRequested: id => shell.openSessions(id)
                    sessions: shell.serverSessions
                    migrations: shell.migrations
                }

                Loader {
                    id: libraryLoader

                    active: false
                    visible: shell.libraryVisible
                    T.SplitView.preferredHeight: Math.round(sidebarRegion.height * 0.55)
                    T.SplitView.minimumHeight: Theme.controlHeight * 8

                    sourceComponent: LibraryPanel {
                        history: shell.historyModel
                        saved: shell.savedModel
                        connections: shell.connections
                        activeConnectionId: editorArea.currentView?.connectionId ?? ""
                        onCopyRequested: (sql, connectionId) => shell.insertSql(sql, connectionId, false)
                        onRunRequested: (sql, connectionId) => shell.insertSql(sql, connectionId, true)
                        onOpenSavedRequested: (sql, connectionId, queryId) => shell.openSaved(sql, connectionId, queryId)
                        onSaveCurrentRequested: shell.saveCurrentQuery()
                        onUseConnectionRequested: id => shell.useConnection(id)
                        onCloseRequested: shell.hideLibrary()
                        Keys.onEscapePressed: shell.hideLibrary()
                    }
                }
            }
        }

        // The editor over its results, and the assistant of the current tab to the right of both.
        QSplitView {
            id: assistantSplit

            T.SplitView.fillWidth: true
            T.SplitView.minimumWidth: Theme.controlHeight * 8
            orientation: Qt.Horizontal
            accessibleName: qsTr("Resize AI assistant")

            onResized: chatWidthSave.restart()

            QSplitView {
                T.SplitView.fillWidth: true
                T.SplitView.minimumWidth: Theme.controlHeight * 6
                orientation: Qt.Vertical
                accessibleName: qsTr("Resize results panel")

                onResized: shell.saveLayout.restart()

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
                        tabs: shell.editorTabs
                        queries: shell.queries
                        connections: shell.connections
                        completion: shell.completion
                        exporter: shell.exporter
                        migrations: shell.migrations
                        structure: shell.structure
                        diagrams: shell.diagrams
                        onOpenTableRequested: (object, target) => {
                            if (target === "data")
                                shell.openData(object);
                            else if (target === "edit")
                                shell.openTableEditor(object);
                            else
                                shell.openStructure(object);
                        }
                        runCommand: shell.commands.cmdRunStatement
                        runNewTabCommand: shell.commands.cmdRunNewTab
                        runAllCommand: shell.commands.cmdRunAll
                        cancelCommand: shell.commands.cmdCancelQuery
                        manualCommand: shell.commands.cmdManualTransactions
                        commitCommand: shell.commands.cmdCommit
                        rollbackCommand: shell.commands.cmdRollback
                        explainCommand: shell.commands.cmdExplain
                        explainAnalyzeCommand: shell.commands.cmdExplainAnalyze
                        ai: shell.ai
                        chatPanelLoader: chatLoader
                        chatSplit: assistantSplit
                        onAiSettingsRequested: (kind, connectionId) => {
                            if (kind === "connection" && connectionId !== "")
                                shell.openConnectionDialog(connectionId, false);
                            else
                                CommandRegistry.trigger(shell.commands.cmdSettings.commandId);
                        }
                        newShortcut: shell.commands.cmdNewTab.shortcutText
                        onNewRequested: CommandRegistry.trigger(shell.commands.cmdNewTab.commandId)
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
                        queries: shell.queries
                        exporter: shell.exporter
                        colorIndex: editorArea.currentView?.colorIndex ?? -1
                        production: editorArea.currentView?.production ?? false
                        onAllClosed: {
                            if (shell.resultsVisible)
                                shell.toggleResults();
                        }
                    }
                }
            }

            // Made the first time the panel opens, and kept (the chats live in AiController).
            Loader {
                id: chatLoader

                active: false
                visible: editorArea.aiPanelVisible
                Keys.onEscapePressed: event => shell.cancelOnEscape(event)
                T.SplitView.preferredWidth: Number(LayoutStore.value("aiChatWidth", editorArea.defaultChatWidth))
                T.SplitView.minimumWidth: Theme.controlHeight * 8
                T.SplitView.maximumWidth: Math.max(T.SplitView.minimumWidth, shell.width * 0.6)

                sourceComponent: AiChatPanel {
                    chat: editorArea.currentChat
                    ai: editorArea.ai
                    connections: shell.connections
                    noticeOpen: !editorArea.noticeSeenBefore
                    onCloseRequested: editorArea.setChatOpen(editorArea.currentTabId, false)
                    onFocusEditorRequested: editorArea.focusEditor()
                    onSettingsRequested: kind => editorArea.aiSettingsRequested(kind, editorArea.currentChat?.connectionId ?? "")
                    onReviewRequested: {
                        if (editorArea.review)
                            editorArea.review.focusTarget.forceActiveFocus(Qt.TabFocusReason);
                    }
                }
            }
        }
    }

    // Waits for the layout to settle after a resize, then stores the width of the assistant.
    Timer {
        id: chatWidthSave

        interval: 300
        onTriggered: {
            if (chatLoader.visible && chatLoader.width > 0)
                LayoutStore.setValue("aiChatWidth", Math.round(chatLoader.width));
        }
    }

    Region {
        id: statusRegion

        readonly property bool queryShown: shell.queries.current.state !== "idle"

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

            // Focusable so keyboard and screen-reader users can read the status.
            Item {
                id: statusItem

                Layout.fillWidth: true
                Layout.preferredHeight: Math.max(Theme.controlHeight, statusGrid.implicitHeight + Theme.spacing * 2)
                activeFocusOnTab: true

                Accessible.role: Accessible.StaticText
                Accessible.name: (statusRegion.queryShown ? shell.queries.current.statusText + ". " : "") + statusText.text + (sidebar.hasCurrent ? ". " + shell.selectedSummary : "") + (shell.tabHistoryOff ? ". " + qsTr("History is off for this connection") : "") + (shell.mods.notice !== "" ? ". " + shell.mods.notice : "") + (shell.cursorSummary !== "" ? ". " + shell.cursorSummary : "")
                Accessible.focusable: true

                // Narrow or zoomed: the query takes a row of its own, so it is never cut.
                GridLayout {
                    id: statusGrid

                    readonly property bool compact: width < Theme.controlHeight * 30

                    anchors.fill: parent
                    anchors.leftMargin: Theme.spacing * 2
                    anchors.rightMargin: Theme.spacing * 2
                    columns: 9
                    rowSpacing: 0
                    columnSpacing: Theme.spacing

                    Icon {
                        Layout.row: 0
                        Layout.column: 0
                        text: sidebar.currentConnected ? Icons.plug : Icons.unplug
                        color: Theme.fgMuted
                    }

                    Text {
                        id: statusText

                        Layout.row: 0
                        Layout.column: 1
                        text: sidebar.currentConnected ? qsTr("Connected") : qsTr("Not connected")
                        font.pointSize: Theme.fontSize
                        color: Theme.fgDefault
                        wrapMode: Text.WordWrap
                    }

                    IconButton {
                        objectName: "reconnectButton"
                        Layout.row: 0
                        Layout.column: 2
                        visible: sidebar.hasCurrent
                        accessibleName: qsTr("Reconnect")
                        iconGlyph: Icons.refreshCw
                        onClicked: CommandRegistry.trigger("connection.reconnect")
                    }

                    // The last or running query of the current tab, beside the connection state. It
                    // takes the spare width, so the items after it stay on the right.
                    RowLayout {
                        id: queryRow

                        Layout.row: statusGrid.compact ? 1 : 0
                        Layout.column: statusGrid.compact ? 0 : 3
                        Layout.columnSpan: statusGrid.compact ? statusGrid.columns : 1
                        visible: !statusGrid.compact || statusRegion.queryShown
                        Layout.fillWidth: true
                        spacing: Theme.spacing

                        Icon {
                            visible: statusRegion.queryShown
                            Layout.leftMargin: Theme.spacing
                            text: shell.queries.current.state === "running" ? Icons.loaderCircle : shell.queries.current.state === "done" ? Icons.circleCheck : shell.queries.current.state === "failed" ? Icons.circleAlert : Icons.info
                            color: shell.queries.current.state === "failed" ? Theme.danger : Theme.fgMuted
                        }

                        Text {
                            id: queryText

                            visible: statusRegion.queryShown

                            Layout.fillWidth: true
                            text: shell.queries.current.statusText
                            font.pointSize: Theme.fontSize
                            color: Theme.fgDefault
                            wrapMode: Text.WordWrap
                        }

                        QButton {
                            id: cancelQueryButton

                            visible: shell.queries.current.running
                            text: qsTr("Cancel")
                            iconGlyph: Icons.square
                            Accessible.name: qsTr("Cancel query")
                            Accessible.description: shell.commands.cmdCancelQuery.shortcutText
                            onClicked: CommandRegistry.trigger(shell.commands.cmdCancelQuery.commandId)
                        }

                        Item {
                            visible: !statusRegion.queryShown
                            Layout.fillWidth: true
                        }
                    }

                    // Keeps the items after it on the right when the query is on its own row.
                    Item {
                        Layout.row: 0
                        Layout.column: 3
                        Layout.fillWidth: true
                        visible: statusGrid.compact
                    }

                    // The connection of the selected node.
                    Text {
                        Layout.row: 0
                        Layout.column: 4
                        // Gives way, on more lines, so the cursor position stays in the window.
                        Layout.fillWidth: true
                        Layout.maximumWidth: implicitWidth
                        visible: sidebar.hasCurrent
                        text: qsTr("Selected: %1").arg(sidebar.currentName)
                        font.pointSize: Theme.fontSize
                        color: Theme.fgMuted
                        wrapMode: Text.Wrap
                    }

                    ProductionBadge {
                        Layout.row: 0
                        Layout.column: 5
                        visible: sidebar.hasCurrent && sidebar.currentProduction
                    }

                    // The connection of the current tab does not record history: icon and words.
                    RowLayout {
                        Layout.row: 0
                        Layout.column: 6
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

                    // What a mod said or the app did about one; it goes away by itself.
                    RowLayout {
                        Layout.row: 0
                        Layout.column: 7
                        visible: shell.mods.notice !== ""
                        Layout.maximumWidth: Theme.controlHeight * 24
                        spacing: Theme.spacing

                        Icon {
                            Layout.alignment: Qt.AlignTop
                            text: Icons.info
                            color: Theme.fgMuted
                        }

                        Text {
                            id: modNotice

                            Layout.fillWidth: true
                            text: shell.mods.notice
                            font.pointSize: Theme.fontSize
                            color: Theme.fgMuted
                            wrapMode: Text.WordWrap
                            Accessible.ignored: true
                        }
                    }

                    // The cursor of the current editor.
                    Text {
                        // Never cut: the other status items give way first.
                        Layout.row: 0
                        Layout.column: 8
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
