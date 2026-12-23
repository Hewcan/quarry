pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import Quarry.Controls

// The content of the Results region (UX.md "Ejecucion"): one tab per statement of the last run (its
// rows, or the message or error it ended with; a single "Results" tab before any), Messages (the
// whole log) and Plan (H9) once a plan was asked for. Every tab can be closed; allClosed() when none
// is left. It shows the state of the current editor tab. A failed statement brings its tab to the
// front without moving the focus; a normal run goes back to the results.
ColumnLayout {
    id: root

    required property var queries // QueryController
    // ExportController (null in tests that do not export).
    property var exporter: null
    readonly property var query: root.queries.current // QueryState
    readonly property alias tabBar: resultsTabs
    readonly property alias exportButton: exportBtn
    readonly property alias messageList: messageList
    // Of the current editor tab's connection, for the header.
    property int colorIndex: -1
    property bool production: false
    // "results" | "messages" | "plan": what is in front (QueryState.pane, one per tab).
    readonly property string pane: root.query.pane
    // The tabs of the bar, rebuilt only when they change.
    property var shownTabs: []
    property bool syncing: false
    // Set by hand: the bar does not report its current item again when its tabs are rebuilt.
    property Item currentTab: null
    readonly property bool planShown: root.query.plan.requested
    readonly property var planView: planLoader.item
    // The grid is created with the first result: nothing of it loads before the first frame.
    // A data tab shows its rows in the editor region; here only its messages.
    readonly property bool needsGrid: root.query.results.columns > 0 && !root.query.edits.active
    property bool gridWanted: false
    // null until the first result.
    readonly property QuarryGrid grid: gridLoader.item as QuarryGrid
    // What Mod+3 focuses: the grid when it has a result, else the tab.
    readonly property Item focusTarget: gridLoader.visible && root.grid && root.pane === "results" ? root.grid.body : root.pane === "plan" && root.planView ? root.planView.focusTarget : root.currentTab
    readonly property alias resultsEmpty: resultsEmptyState
    readonly property alias messagesEmpty: messagesEmptyState

    spacing: 0

    signal allClosed

    // Brings the Plan tab to the front and puts the focus in it (the tree, once there is one).
    function showPlan() {
        if (!planShown)
            return;
        root.query.pane = "plan";
        refresh();
        if (root.planView)
            root.planView.takeFocus();
    }

    function wantedTabs() {
        const q = root.query;
        const list = [];
        for (let i = 0; i < q.sets.count; ++i) {
            const index = q.sets.index(i, 0);
            list.push({
                "pane": "results",
                "row": i,
                "kind": q.sets.data(index, Qt.UserRole + 1),
                "number": q.sets.data(index, Qt.UserRole + 2)
            });
        }
        if (q.sets.count === 0 && !q.emptyClosed)
            list.push({
                "pane": "results",
                "row": -1,
                "kind": "",
                "number": 0
            });
        if (!q.messagesClosed)
            list.push({
                "pane": "messages",
                "row": -1,
                "kind": "",
                "number": 0
            });
        if (root.planShown && !q.planClosed)
            list.push({
                "pane": "plan",
                "row": -1,
                "kind": "",
                "number": 0
            });
        return list;
    }

    // Keeps the bar in step with the state: its tabs, and which one is selected.
    function refresh() {
        const list = wantedTabs();
        syncing = true;
        if (JSON.stringify(list) !== JSON.stringify(shownTabs))
            shownTabs = list;
        let at = list.findIndex(t => t.pane === pane && (t.row < 0 || t.row === root.query.currentResult));
        if (at < 0 && list.length > 0) {
            at = 0;
            root.query.pane = list[0].pane;
        }
        resultsTabs.currentIndex = at;
        currentTab = resultsTabs.itemAt(at);
        syncing = false;
    }

    function closeTab(tab) {
        const hadFocus = resultsTabs.activeFocus || (root.currentTab?.activeFocus ?? false);
        if (tab.row >= 0)
            root.query.closeResult(tab.row);
        else if (tab.pane === "results")
            root.query.closeEmpty();
        else if (tab.pane === "messages")
            root.query.closeMessages();
        else
            root.query.closePlan();
        refresh();
        if (shownTabs.length === 0)
            root.allClosed();
        else if (hadFocus)
            root.currentTab?.forceActiveFocus(Qt.TabFocusReason);
    }

    function titleOf(tab) {
        if (tab.pane === "messages")
            return qsTr("Messages");
        if (tab.pane === "plan")
            return qsTr("Plan");
        if (tab.row < 0)
            return qsTr("Results");
        if (tab.kind === "rows")
            return qsTr("Result %1").arg(tab.number);
        if (tab.kind === "error")
            return qsTr("Error %1").arg(tab.number);
        return qsTr("Statement %1").arg(tab.number);
    }

    // Shown again, or another editor tab, with everything closed: the tabs come back.
    function ensureTabs() {
        refresh();
        if (visible && shownTabs.length === 0) {
            root.query.reopenTabs();
            refresh();
        }
    }

    Component.onCompleted: {
        gridWanted = needsGrid;
        refresh();
    }
    onVisibleChanged: ensureTabs()
    onQueryChanged: ensureTabs()
    onPlanShownChanged: refresh()
    onNeedsGridChanged: {
        if (needsGrid)
            gridWanted = true;
    }

    Connections {
        target: root.query

        function onCurrentResultChanged() {
            root.refresh();
        }

        function onClosedChanged() {
            root.refresh();
        }
    }

    Connections {
        target: root.query.sets

        function onCountChanged() {
            root.refresh();
        }
    }

    Connections {
        target: root.queries

        function onPlanFailed(tabId) {
            const state = root.queries.stateOf(tabId);
            state.pane = state.currentKind === "error" ? "results" : "messages";
            if (state === root.query)
                root.refresh();
        }

        // A normal run: the results come back to the front; the plan stays for the next look.
        function onRunStarted(tabId) {
            if (root.queries.stateOf(tabId) === root.query)
                root.refresh();
        }
    }

    HeaderBand {
        id: band

        Layout.fillWidth: true
        implicitHeight: header.implicitHeight
        colorIndex: root.colorIndex

        RowLayout {
            id: header

            anchors.left: parent.left
            anchors.right: parent.right
            spacing: Theme.spacing

            QTabBar {
                id: resultsTabs

                Layout.fillWidth: true
                accessibleName: qsTr("Results panel tabs")
                tintColor: band.tinted ? band.color : Qt.alpha(Theme.bgSurface, 0)

                onCurrentIndexChanged: {
                    if (!root.syncing)
                        root.currentTab = itemAt(currentIndex);
                    const tab = root.shownTabs[currentIndex];
                    if (root.syncing || !tab)
                        return;
                    root.query.pane = tab.pane;
                    if (tab.row >= 0)
                        root.query.currentResult = tab.row;
                }

                Repeater {
                    model: root.shownTabs

                    QTabButton {
                        required property var modelData

                        text: root.titleOf(modelData)
                        tintColor: resultsTabs.tintColor
                        tintInk: band.controlInk
                        closable: true
                        fitContent: true
                        // Removing the tab from inside its own handler would destroy the sender.
                        onCloseRequested: Qt.callLater(root.closeTab, modelData)
                    }
                }
            }

            ProductionBadge {
                visible: root.production
                framed: band.tinted
            }

            // The loaded rows on the clipboard, in a format that pastes well elsewhere.
            IconButton {
                id: copyResultButton

                objectName: "copyResultButton"
                tintInk: band.controlInk
                accessibleName: qsTr("Copy result")
                iconGlyph: Icons.copy
                enabled: root.pane === "results" && (root.grid?.rowCount ?? 0) > 0 && root.grid.results.columns > 0
                onClicked: copyResultMenu.popup(copyResultButton, 0, copyResultButton.height)

                QMenu {
                    id: copyResultMenu

                    objectName: "copyResultMenu"
                    title: qsTr("Copy result")

                    QMenuItem {
                        text: qsTr("Markdown")
                        onTriggered: root.grid.copyAll("markdown")
                    }
                    QMenuItem {
                        text: qsTr("CSV")
                        onTriggered: root.grid.copyAll("csv")
                    }
                    QMenuItem {
                        text: qsTr("TSV")
                        onTriggered: root.grid.copyAll("tsv")
                    }
                    QMenuItem {
                        text: qsTr("JSON")
                        onTriggered: root.grid.copyAll("json")
                    }
                    QMenuItem {
                        text: qsTr("Plain text")
                        onTriggered: root.grid.copyAll("text")
                    }
                }
            }

            // Export of the current tab (UX.md "Exportacion"). When it cannot, the reason is in a tooltip
            // (the hover goes to the holder: a disabled button gets none) and in its description.
            Item {
                id: exportHolder

                Layout.rightMargin: Theme.spacing
                implicitWidth: exportBtn.implicitWidth
                implicitHeight: exportBtn.implicitHeight

                IconButton {
                    id: exportBtn

                    readonly property string reason: root.exporter?.info.reason ?? ""

                    anchors.fill: parent
                    tintInk: band.controlInk
                    accessibleName: qsTr("Export…")
                    iconGlyph: Icons.download
                    shortcutText: enabled ? CommandRegistry.find("export.open")?.shortcutText ?? "" : ""
                    enabled: (root.exporter?.info.available ?? false) && !(root.exporter?.busy ?? false)
                    Accessible.description: enabled ? shortcutText : reason
                    onClicked: CommandRegistry.trigger("export.open")
                }

                QToolTip {
                    visible: !exportBtn.enabled && exportHover.hovered && exportBtn.reason !== ""
                    delay: 500
                    text: exportBtn.reason
                }

                HoverHandler {
                    id: exportHover
                }
            }
        }
    }

    // The session is already gone: running again opens a new one; this also renews the tree's.
    RowLayout {
        Layout.fillWidth: true
        Layout.margins: Theme.spacing
        visible: root.query.connectionLost
        spacing: Theme.spacing

        Icon {
            text: Icons.unplug
            color: Theme.danger
        }

        Text {
            Layout.fillWidth: true
            text: qsTr("The connection was lost.")
            font.pointSize: Theme.fontSize
            color: Theme.fgDefault
            wrapMode: Text.WordWrap
        }

        QButton {
            objectName: "lostReconnectButton"
            text: qsTr("Reconnect")
            iconGlyph: Icons.refreshCw
            Accessible.name: text
            onClicked: CommandRegistry.trigger("connection.reconnectTab")
        }
    }

    StackLayout {
        Layout.fillWidth: true
        Layout.fillHeight: true
        currentIndex: root.pane === "messages" ? 1 : root.pane === "plan" ? 2 : 0

        Item {
            // A statement without rows: what it ended with.
            Flickable {
                anchors.fill: parent
                anchors.margins: Theme.spacing
                visible: root.query.currentKind !== ""
                clip: true
                contentHeight: note.implicitHeight
                boundsBehavior: Flickable.StopAtBounds

                ColumnLayout {
                    id: note

                    width: parent.width
                    spacing: Theme.spacing

                    ErrorPanel {
                        Layout.fillWidth: true
                        visible: root.query.currentKind === "error"
                        title: root.query.currentTitle
                        message: root.query.currentText
                        hint: root.query.currentLine > 0 ? qsTr("Line %1, column %2").arg(root.query.currentLine).arg(root.query.currentColumn) : ""
                        detail: root.query.currentDetail
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        visible: root.query.currentKind !== "error"
                        spacing: Theme.spacing

                        Icon {
                            Layout.alignment: Qt.AlignTop
                            text: root.query.currentKind === "message" ? Icons.circleCheck : Icons.info
                            color: root.query.currentKind === "message" ? Theme.success : Theme.fgMuted
                        }

                        Text {
                            Layout.fillWidth: true
                            text: root.query.currentDetail === "" ? root.query.currentText : root.query.currentText + "\n" + root.query.currentDetail
                            font.pointSize: Theme.fontSize
                            color: Theme.fgDefault
                            wrapMode: Text.WordWrap
                        }
                    }
                }
            }

            EmptyState {
                id: resultsEmptyState

                anchors.fill: parent
                visible: !gridLoader.visible && root.query.currentKind === ""
                iconGlyph: root.query.running ? Icons.loaderCircle : root.query.state === "done" ? Icons.circleCheck : Icons.table
                title: root.query.edits.active ? qsTr("Rows are shown in the data tab") : root.query.running ? root.query.statusText : root.query.state === "failed" ? qsTr("The query failed") : root.query.state === "cancelled" ? qsTr("Query cancelled") : root.query.state === "done" ? root.query.statusText : qsTr("No results yet")
                message: root.query.edits.active ? qsTr("Errors and what was saved appear in the Messages tab.") : root.query.running ? qsTr("Results appear here when the query ends.") : root.query.state === "failed" ? qsTr("See the Messages tab for the details.") : root.query.state === "done" ? qsTr("This statement returns no rows.") : qsTr("Run a query to see results here.")
            }

            // The rows of the selected result tab, as they stream in.
            Loader {
                id: gridLoader

                anchors.fill: parent
                active: root.gridWanted
                visible: root.needsGrid

                sourceComponent: QuarryGrid {
                    results: root.query.results
                    running: root.query.running
                    queries: root.queries
                    queryTabId: root.queries.tabs ? root.queries.tabs.idOf(root.queries.tabs.currentIndex) : ""
                }
            }
        }

        Item {
            EmptyState {
                id: messagesEmptyState

                anchors.fill: parent
                visible: root.query.messages.count === 0
                iconGlyph: Icons.info
                title: qsTr("No messages.")
                message: qsTr("Errors, notices and affected row counts appear here.")
            }

            ListView {
                id: messageList

                anchors.fill: parent
                anchors.margins: Theme.spacing
                visible: root.query.messages.count > 0
                model: root.query.messages
                clip: true
                spacing: Theme.spacing * 2
                activeFocusOnTab: visible
                boundsBehavior: Flickable.StopAtBounds

                Accessible.role: Accessible.List
                Accessible.name: qsTr("Messages")
                Accessible.focusable: true

                delegate: Item {
                    id: entry

                    required property int index
                    required property string kind
                    required property string type
                    required property string text
                    required property string detail
                    required property int line
                    required property int column

                    width: messageList.width
                    implicitHeight: kind === "error" ? errorPanel.implicitHeight : plain.implicitHeight
                    height: implicitHeight

                    Accessible.role: Accessible.ListItem
                    Accessible.name: type + ": " + text + (line > 0 ? ", " + qsTr("line %1, column %2").arg(line).arg(column) : "")

                    // Errors: icon, the type in words, the message, and the driver text apart.
                    ErrorPanel {
                        id: errorPanel

                        width: parent.width
                        visible: entry.kind === "error"
                        title: entry.type
                        message: entry.text
                        hint: entry.line > 0 ? qsTr("Line %1, column %2").arg(entry.line).arg(entry.column) : ""
                        detail: entry.detail
                    }

                    RowLayout {
                        id: plain

                        width: parent.width
                        visible: entry.kind !== "error"
                        spacing: Theme.spacing

                        // The output of a migration (H12 phase C): a line of stdout has no icon, a
                        // line of stderr says "stderr" and has one, and both are monospaced.
                        Icon {
                            Layout.alignment: Qt.AlignTop
                            visible: entry.kind !== "output"
                            text: entry.kind === "statement" ? Icons.circleCheck : entry.kind === "stderr" ? Icons.triangleAlert : Icons.info
                            color: entry.kind === "statement" ? Theme.success : entry.kind === "stderr" ? Theme.warning : Theme.fgMuted
                        }

                        Text {
                            Layout.fillWidth: true
                            text: entry.kind === "statement" || entry.kind === "cancelled" || entry.kind === "output" ? entry.text : entry.type + ": " + entry.text
                            font.family: entry.kind === "output" || entry.kind === "stderr" ? Theme.monoFontFamily : font.family
                            font.pointSize: Theme.fontSize
                            color: Theme.fgDefault
                            wrapMode: entry.kind === "output" || entry.kind === "stderr" ? Text.WrapAnywhere : Text.WordWrap
                        }
                    }
                }

                FocusRing {
                    shown: messageList.activeFocus
                    inset: true
                }
            }
        }

        // The plan of the last Explain of this editor tab. The view is created with the first one.
        Item {
            Loader {
                id: planLoader

                anchors.fill: parent
                active: root.planShown

                sourceComponent: PlanView {
                    plan: root.query.plan
                }
            }
        }
    }
}
