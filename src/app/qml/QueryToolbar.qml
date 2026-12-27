pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import Quarry.Controls

// The query toolbar of one tab, above it in its pane. A tab that only needs to say it is on a
// production connection (structure, diagram, migration) shows the badge alone.
ColumnLayout {
    id: bar

    required property bool editor
    required property bool activePane
    required property bool production
    required property int colorIndex
    required property string connectionId
    property var queries: null
    // The state of this tab's query (null for a tab without SQL).
    property var queryState: null
    property var runCommand: null
    property var runNewTabCommand: null
    property var runAllCommand: null
    property var cancelCommand: null
    property var manualCommand: null
    property var commitCommand: null
    property var rollbackCommand: null
    property var explainCommand: null
    property var explainAnalyzeCommand: null

    readonly property bool settled: (queryState?.transactionOpen ?? false) && !(queryState?.running ?? true)
    readonly property bool canExplain: editor && connectionId !== "" && (queries?.supportsExplain(connectionId) ?? false)

    readonly property alias toolRow: queryBar
    readonly property alias runButton: runBtn
    readonly property alias runAllButton: runAllBtn
    readonly property alias cancelButton: cancelBtn
    readonly property alias explainButton: explainBtn
    readonly property alias explainAnalyzeButton: analyzeBtn

    // A button of this pane was used: it is the pane the command has to act on.
    signal activated

    function run(command) {
        activated();
        CommandRegistry.trigger(command.commandId);
    }

    spacing: 0

    HeaderBand {
        id: band

        Layout.fillWidth: true
        implicitHeight: queryBar.implicitHeight + Theme.spacing * 2
        plainColor: Qt.alpha(Theme.bgSurface, 0)
        colorIndex: bar.colorIndex
        visible: bar.editor || bar.production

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

                command: bar.runCommand
                idleEnabled: true
                iconGlyph: Icons.play
            }

            QueryButton {
                objectName: "runNewTabButton"
                tintInk: band.controlInk

                command: bar.runNewTabCommand
                idleEnabled: true
                iconGlyph: Icons.play
                badgeGlyph: Icons.plus
            }

            QueryButton {
                id: runAllBtn
                tintInk: band.controlInk

                command: bar.runAllCommand
                idleEnabled: true
                iconGlyph: Icons.listVideo
            }

            QueryButton {
                id: cancelBtn
                tintInk: band.controlInk

                command: bar.cancelCommand
                idleEnabled: bar.queryState?.running ?? false
                iconGlyph: Icons.square
            }

            IconButton {
                id: explainBtn
                tintInk: band.controlInk

                visible: bar.editor
                accessibleName: bar.explainCommand?.title ?? ""
                shortcutText: enabled ? bar.explainCommand?.shortcutText ?? "" : ""
                iconGlyph: Icons.listTree
                enabled: bar.activePane ? bar.explainCommand?.enabled ?? false : bar.canExplain
                Accessible.description: enabled ? shortcutText : qsTr("Not available: this connection's engine cannot show a query plan.")
                onClicked: bar.run(bar.explainCommand)
            }

            IconButton {
                id: analyzeBtn
                tintInk: band.controlInk

                visible: bar.editor
                accessibleName: bar.explainAnalyzeCommand?.title ?? ""
                shortcutText: enabled ? bar.explainAnalyzeCommand?.shortcutText ?? "" : ""
                iconGlyph: Icons.gauge
                enabled: bar.activePane ? bar.explainAnalyzeCommand?.enabled ?? false : bar.canExplain
                Accessible.description: enabled ? shortcutText : qsTr("Not available: this connection's engine cannot show a query plan.")
                onClicked: bar.run(bar.explainAnalyzeCommand)
            }

            QCheckBox {
                id: manualBox
                tintInk: band.controlInk

                visible: bar.editor && bar.manualCommand !== null
                text: bar.manualCommand?.title ?? ""
                enabled: bar.activePane ? bar.manualCommand?.enabled ?? false : !(bar.queryState?.running ?? true)
                checked: (bar.queryState?.manualTransaction ?? false)
                // The command decides (it can refuse); the binding is restored after the click.
                onToggled: {
                    bar.run(bar.manualCommand);
                    checked = Qt.binding(() => (bar.queryState?.manualTransaction ?? false));
                }
            }

            QButton {
                id: commitBtn
                tintInk: band.controlInk

                visible: manualBox.visible && (bar.queryState?.manualTransaction ?? false)
                text: qsTr("Commit")
                enabled: bar.activePane ? bar.commitCommand?.enabled ?? false : bar.settled
                Accessible.description: qsTr("Makes the pending statements permanent.")
                onClicked: bar.run(bar.commitCommand)
            }

            QButton {
                id: rollbackBtn
                tintInk: band.controlInk

                visible: commitBtn.visible
                text: qsTr("Roll back")
                enabled: bar.activePane ? bar.rollbackCommand?.enabled ?? false : bar.settled
                Accessible.description: qsTr("Undoes the pending statements.")
                onClicked: bar.run(bar.rollbackCommand)
            }

            // Icon and text: the state is never only a colour.
            Row {
                id: pendingRow

                readonly property bool open: (bar.queryState?.transactionOpen ?? false)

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
                    text: bar.queryState?.transactionText ?? ""
                    font.pointSize: Theme.fontSize
                    color: band.ink
                }
            }

            ProductionBadge {
                id: connectionBadge

                height: runBtn.height
                visible: bar.production
                framed: band.tinted
            }
        }
    }

    // Engine caveat of manual mode (MySQL commits at DDL), in plain words under the toolbar.
    Text {
        Layout.fillWidth: true
        Layout.leftMargin: Theme.spacing
        Layout.rightMargin: Theme.spacing
        visible: bar.editor && (bar.queryState?.manualTransaction ?? false) && text !== ""
        text: bar.queryState?.transactionNote ?? ""
        font.pointSize: Theme.fontSize
        color: Theme.fgDefault
        wrapMode: Text.WordWrap
    }

    // A button for a Command of the editor: name, tooltip shortcut and enabled state follow it.
    component QueryButton: IconButton {
        property var command: null
        // The state while another pane is the active one.
        property bool idleEnabled: false

        visible: bar.editor
        accessibleName: command?.title ?? ""
        shortcutText: command?.shortcutText ?? ""
        enabled: command !== null && (bar.activePane ? command.enabled : idleEnabled)
        onClicked: bar.run(command)
    }
}
