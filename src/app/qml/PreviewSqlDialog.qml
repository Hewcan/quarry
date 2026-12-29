pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import Quarry.Controls

// Preview SQL (H2): every statement exactly as the builder made it, with its numbered parameter
// values (NULL shown as NULL). What Save changes sends is this same list. The focus starts on the
// list so the statements can be read with the arrow keys.
QDialog {
    id: root

    property string tabId: ""
    // [{number, row, sql, parameters: [{number, text}]}]
    property var statements: []
    readonly property alias list: statementList
    readonly property alias closeButton: closeBtn
    readonly property alias saveButton: saveBtn
    readonly property string summary: statements.length === 1 ? qsTr("1 statement will run in one transaction.") : qsTr("%1 statements will run in one transaction.").arg(statements.length)

    signal saveRequested(string tabId)

    function openFor(id, list) {
        tabId = id;
        statements = list;
        open();
    }

    title: qsTr("Preview SQL")
    width: Math.min(implicitWidth, parent.width - Theme.controlHeight)

    onOpened: statementList.forceActiveFocus(Qt.TabFocusReason)

    contentItem: ColumnLayout {
        spacing: Theme.spacing * 3

        Text {
            Layout.fillWidth: true
            Layout.preferredWidth: Theme.controlHeight * 24
            text: root.summary
            font.pointSize: Theme.fontSize
            color: Theme.fgDefault
            wrapMode: Text.WordWrap
        }

        StatementList {
            id: statementList

            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(contentHeight, Theme.controlHeight * 14)
            model: root.statements
        }

        RowLayout {
            Layout.alignment: Qt.AlignRight
            spacing: Theme.spacing * 2

            QButton {
                id: closeBtn

                text: qsTr("Close")
                onClicked: root.close()
            }

            QButton {
                id: saveBtn

                text: qsTr("Save changes")
                variant: "primary"
                iconGlyph: Icons.save
                onClicked: {
                    root.close();
                    root.saveRequested(root.tabId);
                }
            }
        }
    }
}
