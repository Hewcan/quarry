pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Quarry.Controls

// The content of the Editor region: the tab bar, the query bar (run, cancel, plan), the editors
// (one per tab, created the first time the tab is shown and kept so each keeps its undo history
// and scroll position) and the empty state when no tab is open.
ColumnLayout {
    id: root

    required property var tabs // EditorTabsModel
    required property var queries // QueryController
    required property var connections // ConnectionController
    property string newShortcut: ""
    property var completion: null // CompletionController
    property var exporter: null // ExportController: the data tabs' Export button
    // MigrationController: the migration tabs read their code through it.
    property var migrations: null
    // StructureController: the structure tabs read through it, the data tabs know their foreign keys.
    property var structure: null
    // ErDiagramController: the ER diagram tabs read through it.
    property var diagrams: null
    // AiController (H13): the chat panel of each query tab. Optional.
    property var ai: null
    // The commands behind the query bar's buttons (null in tests that do not have them).
    property var runCommand: null
    property var runNewTabCommand: null
    property var runAllCommand: null
    property var cancelCommand: null
    property var manualCommand: null
    property var commitCommand: null
    property var rollbackCommand: null
    property var explainCommand: null
    property var explainAnalyzeCommand: null
    // The last thing sent to the screen reader (tests read it; it is not shown).
    property string lastAnnouncement: ""
    property string errorMessage: ""
    property string errorDetail: ""
    property int editorRevision: 0
    // The tab being dragged and the row it would take (-1 = none).
    property int draggedRow: -1
    property int dropTarget: -1

    // The view of the current tab (a SqlEditor, a DataTab, a StructureTab or a MigrationTab), null when there is none
    // (or it is not created yet).
    readonly property var currentView: {
        const holder = root.editorRevision >= 0 ? editors.itemAt(root.tabs.currentIndex) as Loader : null;
        return holder ? holder.item : null;
    }
    readonly property var currentEditor: currentView && currentView.isEditor ? currentView : null
    readonly property var currentMigration: currentView && currentView.isMigration === true ? currentView : null
    readonly property var currentStructure: currentView && currentView.isStructure === true ? currentView : null
    readonly property var currentDiagram: currentView && currentView.isDiagram === true ? currentView : null
    readonly property var currentData: currentView && !currentView.isEditor && currentMigration === null && currentStructure === null && currentDiagram === null ? currentView : null
    readonly property Item defaultFocus: reviewLoader.item ? reviewLoader.item.focusTarget : currentView ? currentView.edit : emptyView
    readonly property alias tabBar: bar
    readonly property alias emptyState: emptyView
    readonly property alias queryBar: queryBar
    readonly property alias runButton: runBtn
    readonly property alias runAllButton: runAllBtn
    readonly property alias cancelButton: cancelBtn
    readonly property alias explainButton: explainBtn
    readonly property alias explainAnalyzeButton: analyzeBtn

    // ---- the AI assistant (H13 phase C) ----
    // Which tabs have their panel open (by tab id). Never stored: every run starts closed.
    property var chatOpen: ({})
    property int chatOpenRevision: 0
    readonly property string currentTabId: {
        const row = root.tabs.currentIndex;
        return row >= 0 ? root.tabs.idOf(row) : "";
    }
    readonly property bool aiPanelVisible: {
        root.chatOpenRevision;
        return root.currentEditor !== null && root.chatOpen[root.currentTabId] === true;
    }
    // The chat of the current tab, null until its panel was opened once (nothing exists before).
    readonly property var currentChat: {
        if (root.ai === null || root.currentEditor === null)
            return null;
        root.ai.chatCount;
        return root.ai.existingChat(root.currentTabId);
    }
    // The panel is placed by the window, to the right of the editor and the results.
    property Loader chatPanelLoader: null
    property Item chatSplit: null
    readonly property alias reviewLoader: reviewLoader
    readonly property var chatPanel: chatPanelLoader?.item ?? null
    readonly property var review: reviewLoader.item
    readonly property int defaultChatWidth: Theme.controlHeight * 12
    // The notice of the panel is open the first time it is ever shown, then folded.
    property bool noticeSeenBefore: LayoutStore.value("aiNoticeSeen", false) === true || LayoutStore.value("aiNoticeSeen", false) === "true"

    signal newRequested
    signal closeRequested(int row)
    // A structure tab asks to open a table: `object` is the tree's shape ({connectionId, parts, kind,
    // name, openable}) and `target` "structure" or "data".
    signal openTableRequested(var object, string target)
    // The chat panel asks to open the settings: "connection" (the connection's AI options) or "app".
    signal aiSettingsRequested(string kind, string connectionId)

    // Shows the name field over the current query tab.
    function renameCurrentTab() {
        const tab = bar.itemAt(tabs.currentIndex);
        if (tab && tabs.isQuery(tabs.currentIndex))
            tab.startRename();
    }

    // The row a tab dragged to `x` (in the bar) would take.
    function dropRow(x) {
        for (let i = 0; i < bar.count; ++i) {
            const item = bar.itemAt(i);
            if (item && x < item.mapToItem(bar, item.width, 0).x)
                return i;
        }
        return bar.count - 1;
    }

    // Opens or closes the assistant of the current query tab. The panel and its objects are made
    // the first time it opens.
    function toggleChat() {
        if (currentEditor === null || ai === null)
            return;
        setChatOpen(currentTabId, !aiPanelVisible);
    }

    function setChatOpen(tabId, open) {
        if (tabId === "")
            return;
        if (open && ai.chatFor(tabId) === null)
            return;
        const next = Object.assign({}, chatOpen);
        next[tabId] = open;
        chatOpen = next;
        chatOpenRevision++;
        if (open) {
            if (chatPanelLoader)
                chatPanelLoader.active = true;
            announce(qsTr("AI assistant opened"));
            Qt.callLater(() => {
                if (root.chatPanel)
                    root.chatPanel.focusTarget.forceActiveFocus(Qt.TabFocusReason);
                // From now on the notice starts folded.
                LayoutStore.setValue("aiNoticeSeen", true);
            });
        } else {
            announce(qsTr("AI assistant closed"));
            focusEditor();
        }
    }

    function closeAllChats() {
        chatOpen = ({});
        chatOpenRevision++;
    }

    // Reset layout: the record panels of the data tabs close and go back to their width.
    function resetRecordPanels() {
        for (let i = 0; i < editors.count; ++i) {
            const view = (editors.itemAt(i) as Loader)?.item;
            if (view && view.recordOpen !== undefined) {
                view.closeRecord();
                view.resetRecordWidth();
            }
        }
    }

    function focusEditor() {
        Qt.callLater(() => {
            const target = root.defaultFocus;
            if (target)
                target.forceActiveFocus(Qt.OtherFocusReason);
        });
    }

    function resetChatWidth() {
        if (chatPanelLoader)
            chatPanelLoader.T.SplitView.preferredWidth = defaultChatWidth;
    }

    function announce(text, assertive) {
        lastAnnouncement = text;
        root.Accessible.announce(text, assertive ? Accessible.Assertive : Accessible.Polite);
    }

    spacing: 0

    Connections {
        target: root.tabs

        function onRowsMoved() {
            root.editorRevision++;
        }

        function onFailed(message, detail) {
            root.errorMessage = message;
            root.errorDetail = detail;
            root.announce(message, true);
        }
    }

    RowLayout {
        Layout.fillWidth: true
        Layout.fillHeight: false // its fill-height child would otherwise make the whole row grow
        spacing: 0

        QTabBar {
            id: bar

            Layout.fillWidth: true
            accessibleName: qsTr("Editor tabs")
            currentIndex: root.tabs.currentIndex
            onCurrentIndexChanged: {
                if (currentIndex >= 0 && currentIndex !== root.tabs.currentIndex)
                    root.tabs.currentIndex = currentIndex;
            }

            Repeater {
                model: root.tabs

                QTabButton {
                    id: tab

                    required property int index
                    required property string title
                    // A migration's name without its date prefix.
                    required property string displayTitle
                    required property string connectionName
                    required property int colorIndex
                    required property bool production
                    required property string tabKind
                    required property bool modified
                    property bool renaming: false
                    readonly property bool dropHere: root.draggedRow >= 0 && root.dropTarget === index && root.draggedRow !== index

                    function startRename() {
                        renaming = true;
                    }

                    function endRename(accept, value) {
                        if (!renaming)
                            return;
                        renaming = false;
                        if (accept)
                            root.tabs.renameTab(index, value);
                        root.focusEditor();
                    }

                    text: displayTitle
                    fullTitle: title
                    closable: LayoutConfig.showTabCloseButtons
                    fitContent: true
                    tintColor: tint.fill
                    tintInk: tint.ink
                    shadeUnselected: true
                    Accessible.name: title + (tabKind === "data" ? ", " + qsTr("table data") : tabKind === "structure" ? ", " + qsTr("table structure") : tabKind === "diagram" ? ", " + qsTr("ER diagram") : tabKind === "migration" ? ", " + qsTr("migration") : "") + (connectionName !== "" ? ", " + connectionName : "") + (production ? ", " + qsTr("production") : "") + (modified ? ", " + qsTr("unsaved changes") : "")
                    onCloseRequested: root.closeRequested(index)
                    onDoubleClicked: {
                        if (tabKind === "query")
                            startRename();
                    }
                    Keys.onPressed: event => {
                        if (event.key === Qt.Key_F2 && tab.tabKind === "query") {
                            tab.startRename();
                            event.accepted = true;
                        }
                    }

                    // Dragged along the bar, it takes the place of the tab it is dropped on.
                    DragHandler {
                        target: null
                        yAxis.enabled: false
                        enabled: !tab.renaming
                        grabPermissions: PointerHandler.CanTakeOverFromAnything
                        onActiveChanged: {
                            if (active) {
                                root.draggedRow = tab.index;
                                root.dropTarget = tab.index;
                                return;
                            }
                            const from = root.draggedRow;
                            const to = root.dropTarget;
                            root.draggedRow = -1;
                            if (from >= 0 && to >= 0 && from !== to)
                                root.tabs.moveTab(from, to);
                        }
                        onCentroidChanged: {
                            if (active)
                                root.dropTarget = root.dropRow(tab.mapToItem(bar, centroid.position.x, 0).x);
                        }
                    }

                    // Where the dragged tab would land.
                    Rectangle {
                        visible: tab.dropHere
                        x: root.draggedRow > tab.index ? 0 : tab.width - width
                        width: Theme.focusRingWidth * 2
                        height: tab.height
                        color: tab.tinted ? tab.ink : Theme.accent
                        z: 2
                    }

                    Loader {
                        anchors.fill: parent
                        anchors.margins: Theme.focusRingWidth
                        active: tab.renaming
                        z: 3

                        sourceComponent: QTextField {
                            text: tab.title
                            accessibleName: qsTr("Name of the query")
                            Component.onCompleted: {
                                forceActiveFocus(Qt.TabFocusReason);
                                selectAll();
                            }
                            onAccepted: tab.endRename(true, text)
                            Keys.onEscapePressed: tab.endRename(false, "")
                            onActiveFocusChanged: {
                                if (!activeFocus)
                                    tab.endRename(true, text);
                            }
                        }
                    }

                    // The color of the tab's connection is its background.
                    ConnectionTint {
                        id: tint

                        colorIndex: tab.colorIndex
                    }

                    // A migration or a structure tab is told apart by its icon, unsaved changes by a
                    // dot (the name says both as well).
                    leading: [
                        Icon {
                            visible: tab.tabKind === "migration" || tab.tabKind === "structure" || tab.tabKind === "diagram"
                            text: tab.tabKind === "structure" || tab.tabKind === "diagram" ? Icons.tableProperties : Icons.fileCode
                            color: tab.tinted ? tab.ink : Theme.fgMuted
                        },
                        Rectangle {
                            visible: tab.modified
                            implicitWidth: Theme.spacing * 2
                            implicitHeight: implicitWidth
                            radius: width / 2
                            color: tab.tinted ? tab.ink : Theme.fgDefault
                        }
                    ]
                }
            }
        }

        Rectangle {
            Layout.fillHeight: true
            implicitWidth: newButton.implicitWidth + Theme.spacing
            color: Theme.bgSurface

            Rectangle {
                anchors.bottom: parent.bottom
                width: parent.width
                height: 1
                color: Theme.borderDefault
            }

            IconButton {
                id: newButton

                anchors.centerIn: parent
                accessibleName: qsTr("New query")
                shortcutText: root.newShortcut
                iconGlyph: Icons.plus
                onClicked: root.newRequested()
            }
        }
    }

    // The query bar, right above the editor: run, run all, cancel and the query plan (UX.md "Plan
    // de consulta (H9)"). Only query tabs have them: a data or a migration tab has no statement to
    // run. The connection chooser lives in the application toolbar (MainWindow); the color of the
    // connection is the tab's background and PRODUCTION is in the tab and here, next to the buttons.
    // A Flow: at 200% zoom the badge drops to a second line instead of leaving the window.
    HeaderBand {
        id: band

        Layout.fillWidth: true
        implicitHeight: queryBar.implicitHeight + Theme.spacing * 2
        plainColor: Qt.alpha(Theme.bgSurface, 0)
        colorIndex: root.currentView?.colorIndex ?? -1
        // Not the badge's own `visible`: it stays false while this bar is hidden.
        visible: root.currentEditor !== null || (root.currentData === null && (root.currentView?.production ?? false))

        Flow {
            id: queryBar

            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: Theme.spacing
            spacing: Theme.spacing

            Accessible.role: Accessible.ToolBar
            Accessible.name: qsTr("Query toolbar")

            QueryButton {
                id: runBtn
                tintInk: band.controlInk

                command: root.runCommand
                iconGlyph: Icons.play
            }

            QueryButton {
                objectName: "runNewTabButton"
                tintInk: band.controlInk

                command: root.runNewTabCommand
                iconGlyph: Icons.listPlus
            }

            QueryButton {
                id: runAllBtn
                tintInk: band.controlInk

                command: root.runAllCommand
                iconGlyph: Icons.listVideo
            }

            QueryButton {
                id: cancelBtn
                tintInk: band.controlInk

                command: root.cancelCommand
                iconGlyph: Icons.square
            }

            IconButton {
                id: explainBtn
                tintInk: band.controlInk

                visible: root.currentEditor !== null
                accessibleName: root.explainCommand?.title ?? ""
                shortcutText: enabled ? root.explainCommand?.shortcutText ?? "" : ""
                iconGlyph: Icons.listTree
                enabled: root.explainCommand?.enabled ?? false
                Accessible.description: enabled ? shortcutText : qsTr("Not available: this connection's engine cannot show a query plan.")
                onClicked: CommandRegistry.trigger(root.explainCommand.commandId)
            }

            IconButton {
                id: analyzeBtn
                tintInk: band.controlInk

                visible: root.currentEditor !== null
                accessibleName: root.explainAnalyzeCommand?.title ?? ""
                shortcutText: enabled ? root.explainAnalyzeCommand?.shortcutText ?? "" : ""
                iconGlyph: Icons.gauge
                enabled: root.explainAnalyzeCommand?.enabled ?? false
                Accessible.description: enabled ? shortcutText : qsTr("Not available: this connection's engine cannot show a query plan.")
                onClicked: CommandRegistry.trigger(root.explainAnalyzeCommand.commandId)
            }

            QCheckBox {
                id: manualBox
                tintInk: band.controlInk

                visible: root.currentEditor !== null && root.manualCommand !== null
                text: root.manualCommand?.title ?? ""
                enabled: root.manualCommand?.enabled ?? false
                checked: root.queries.current.manualTransaction
                // The command decides (it can refuse); the binding is restored after the click.
                onToggled: {
                    CommandRegistry.trigger(root.manualCommand.commandId);
                    checked = Qt.binding(() => root.queries.current.manualTransaction);
                }
            }

            QButton {
                id: commitBtn
                tintInk: band.controlInk

                visible: manualBox.visible && root.queries.current.manualTransaction
                text: qsTr("Commit")
                enabled: root.commitCommand?.enabled ?? false
                Accessible.description: qsTr("Makes the pending statements permanent.")
                onClicked: CommandRegistry.trigger(root.commitCommand.commandId)
            }

            QButton {
                id: rollbackBtn
                tintInk: band.controlInk

                visible: commitBtn.visible
                text: qsTr("Roll back")
                enabled: root.rollbackCommand?.enabled ?? false
                Accessible.description: qsTr("Undoes the pending statements.")
                onClicked: CommandRegistry.trigger(root.rollbackCommand.commandId)
            }

            // Icon and text: the state is never only a colour.
            Row {
                id: pendingRow

                readonly property bool open: root.queries.current.transactionOpen

                visible: commitBtn.visible
                height: runBtn.height
                spacing: Theme.spacing
                Accessible.role: Accessible.StaticText
                Accessible.name: pendingText.text

                Icon {
                    anchors.verticalCenter: parent.verticalCenter
                    text: pendingRow.open ? Icons.clock : Icons.circleCheck
                    color: band.ink
                }

                Text {
                    id: pendingText

                    anchors.verticalCenter: parent.verticalCenter
                    text: root.queries.current.transactionText
                    font.pointSize: Theme.fontSize
                    color: band.ink
                }
            }

            ProductionBadge {
                id: connectionBadge

                height: runBtn.height
                visible: root.currentView?.production ?? false
                framed: band.tinted
            }
        }
    }

    // Engine caveat of manual mode (MySQL commits at DDL), in plain words under the toolbar.
    Text {
        Layout.fillWidth: true
        Layout.leftMargin: Theme.spacing
        Layout.rightMargin: Theme.spacing
        visible: root.currentEditor !== null && root.queries.current.manualTransaction && text !== ""
        text: root.queries.current.transactionNote
        font.pointSize: Theme.fontSize
        color: Theme.fgDefault
        wrapMode: Text.WordWrap
    }

    // A button for a Command of the editor: name, tooltip shortcut and enabled state follow it.
    component QueryButton: IconButton {
        property var command: null

        visible: root.currentEditor !== null
        accessibleName: command?.title ?? ""
        shortcutText: command?.shortcutText ?? ""
        enabled: command?.enabled ?? false
        onClicked: CommandRegistry.trigger(command.commandId)
    }

    // A tab could not be stored: said in plain language, with the driver text below.
    Loader {
        Layout.fillWidth: true
        Layout.margins: Theme.spacing * 2
        active: root.errorMessage !== ""
        visible: active
        sourceComponent: ErrorPanel {
            title: qsTr("Your queries could not be saved")
            message: root.errorMessage
            detail: root.errorDetail
        }
    }

    // The editors.
    Item {
        id: stackHost

        Layout.fillWidth: true
        Layout.fillHeight: true
        visible: root.tabs.count > 0

        StackLayout {
            id: stack

            anchors.fill: parent
            // While the proposal of Claude is under review the editor under it takes no keys.
            enabled: reviewLoader.item === null
            currentIndex: root.tabs.currentIndex

            Repeater {
                id: editors

                model: root.tabs

                onItemAdded: root.editorRevision++
                onItemRemoved: root.editorRevision++

                Loader {
                    id: holder

                    required property int index
                    required property string tabId
                    required property string title
                    required property string connectionId
                    required property string connectionName
                    required property string tabKind
                    required property string definition
                    required property bool production
                    required property int colorIndex
                    property bool shown: false

                    // Sized from the stack itself: a Loader that turns active after the stack's last
                    // layout pass would otherwise stay 0x0 until the next one (seen on Linux CI).
                    width: stack.width
                    height: stack.height
                    active: shown || StackLayout.isCurrentItem
                    onItemChanged: root.editorRevision++
                    StackLayout.onIsCurrentItemChanged: {
                        if (StackLayout.isCurrentItem)
                            shown = true;
                    }

                    sourceComponent: holder.tabKind === "data" ? dataComponent : holder.tabKind === "structure" ? structureComponent : holder.tabKind === "diagram" ? diagramComponent : holder.tabKind === "migration" ? migrationComponent : editorComponent

                    Component {
                        id: dataComponent

                        DataTab {
                            anchors.fill: parent
                            tabs: root.tabs
                            row: holder.index
                            queryState: root.queries.stateOf(holder.tabId)
                            tabTitle: holder.title
                            connectionId: holder.connectionId
                            connectionName: holder.connectionName
                            production: holder.production
                            colorIndex: holder.colorIndex
                            exporter: root.exporter
                            queries: root.queries
                            tabId: holder.tabId
                            structure: root.structure
                        }
                    }

                    Component {
                        id: structureComponent

                        StructureTab {
                            anchors.fill: parent
                            tabs: root.tabs
                            row: holder.index
                            structure: root.structure
                            tabId: holder.tabId
                            tabTitle: holder.title
                            connectionId: holder.connectionId
                            connectionName: holder.connectionName
                            production: holder.production
                            colorIndex: holder.colorIndex
                            onOpenTableRequested: (object, target) => root.openTableRequested(object, target)
                        }
                    }

                    Component {
                        id: diagramComponent

                        ErDiagramTab {
                            anchors.fill: parent
                            tabs: root.tabs
                            row: holder.index
                            diagrams: root.diagrams
                            tabId: holder.tabId
                            tabTitle: holder.title
                            connectionId: holder.connectionId
                            connectionName: holder.connectionName
                            production: holder.production
                            colorIndex: holder.colorIndex
                        }
                    }

                    Component {
                        id: migrationComponent

                        MigrationTab {
                            anchors.fill: parent
                            tabs: root.tabs
                            row: holder.index
                            migrations: root.migrations
                            queries: root.queries
                            tabId: holder.tabId
                            tabTitle: holder.title
                            connectionId: holder.connectionId
                            database: root.tabs.migrationDatabaseOf(holder.index)
                            connectionName: holder.connectionName
                            production: holder.production
                            colorIndex: holder.colorIndex
                        }
                    }

                    Component {
                        id: editorComponent

                        SqlEditor {
                            anchors.fill: parent
                            tabs: root.tabs
                            row: holder.index
                            queryState: root.queries.stateOf(holder.tabId)
                            tabTitle: holder.title
                            connectionId: holder.connectionId
                            connectionName: holder.connectionName
                            definition: holder.definition
                            production: holder.production
                            colorIndex: holder.colorIndex
                            completion: root.completion
                            placeholder: qsTr("Write SQL here. %1 runs the current statement.").arg(CommandRegistry.displayShortcut("Ctrl+Enter"))
                        }
                    }
                }
            }
        }

        // The review of Claude's proposal covers the editor of the tab; Apply writes into it.
        Loader {
            id: reviewLoader

            anchors.fill: parent
            active: (root.currentChat?.diff ?? null) !== null
            sourceComponent: AiDiffReview {
                chat: root.currentChat
                currentText: root.currentEditor ? root.currentEditor.edit.text : ""
                tabTitle: root.currentEditor?.tabTitle ?? ""
                onAnnounce: (text, assertive) => root.announce(text, assertive)
                onApplyRequested: text => {
                    const editor = root.currentEditor;
                    const chat = root.currentChat;
                    if (editor === null || chat === null)
                        return;
                    editor.applyText(text);
                    chat.diffApplied();
                    root.announce(qsTr("Changes applied to the script. Nothing was run."));
                    root.focusEditor();
                }
                onDiscardRequested: {
                    const chat = root.currentChat;
                    if (chat)
                        chat.discardDiff();
                    root.announce(qsTr("Review discarded. The script was not changed."));
                    root.focusEditor();
                }
            }
        }
    }

    EmptyState {
        id: emptyView

        Layout.fillWidth: true
        Layout.fillHeight: true
        visible: root.tabs.count === 0
        focusable: true
        iconGlyph: Icons.fileCode
        title: qsTr("No query open")
        message: qsTr("Write SQL here. %1 runs the current statement.").arg(CommandRegistry.displayShortcut("Ctrl+Enter"))

        QButton {
            Layout.alignment: Qt.AlignHCenter
            text: qsTr("New query")
            iconGlyph: Icons.plus
            variant: "primary"
            onClicked: root.newRequested()
        }
    }
}
