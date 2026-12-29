pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import Quarry.Controls

// Confirms ending a session of the server (H32). Terminate is never the default button; on a
// production connection it stays disabled until the connection name has been typed (UX.md section 1).
QDialog {
    id: root

    property string sessionId: ""
    property string summary: ""
    property string connectionName: ""
    property bool production: false
    readonly property alias nameField: nameInput.field
    readonly property alias cancelButton: cancelBtn
    readonly property alias terminateButton: terminateBtn
    readonly property bool confirmed: !production || nameInput.matches
    readonly property string question: qsTr("Terminate session %1 of “%2”? Its connection is closed, the query it is running stops and its open transaction is rolled back.").arg(sessionId).arg(connectionName)

    signal terminateConfirmed(string sessionId, string typedName)

    function openFor(id, text, name, isProduction) {
        sessionId = id;
        summary = text;
        connectionName = name;
        production = isProduction;
        open();
    }

    title: qsTr("Terminate session")
    accessibleDescription: question + " " + summary
    width: Math.min(implicitWidth, parent.width - Theme.controlHeight)

    onAboutToShow: nameInput.clear()
    // Production: the field is the next step. Otherwise the safe button gets the focus.
    onOpened: (production ? nameInput.field : cancelBtn).forceActiveFocus(Qt.TabFocusReason)

    contentItem: ColumnLayout {
        spacing: Theme.spacing * 3

        Text {
            Layout.fillWidth: true
            Layout.preferredWidth: Theme.controlHeight * 16
            text: root.question
            textFormat: Text.PlainText
            font.pointSize: Theme.fontSize
            color: Theme.fgDefault
            wrapMode: Text.WordWrap
        }

        Text {
            Layout.fillWidth: true
            Layout.preferredWidth: Theme.controlHeight * 16
            text: root.summary
            textFormat: Text.PlainText
            font.pointSize: Theme.fontSize
            color: Theme.fgMuted
            wrapMode: Text.Wrap
            maximumLineCount: 6
            elide: Text.ElideRight
        }

        ProductionBadge {
            visible: root.production
        }

        Text {
            Layout.fillWidth: true
            visible: root.production
            text: qsTr("This is a production connection. Type its name to confirm.")
            font.pointSize: Theme.fontSize
            color: Theme.fgDefault
            wrapMode: Text.WordWrap
        }

        TypeToConfirm {
            id: nameInput

            Layout.fillWidth: true
            visible: root.production
            expected: root.connectionName
            accessibleName: qsTr("Type the connection name to confirm")
            pendingText: qsTr("Terminate stays disabled until the name matches exactly, capitals included.")
        }

        RowLayout {
            Layout.alignment: Qt.AlignRight
            spacing: Theme.spacing * 2

            QButton {
                id: cancelBtn

                text: qsTr("Cancel")
                onClicked: root.close()
            }

            QButton {
                id: terminateBtn

                text: qsTr("Terminate")
                variant: "danger"
                enabled: root.confirmed
                Accessible.description: root.confirmed ? "" : qsTr("Type the connection name to enable Terminate")
                onClicked: {
                    root.terminateConfirmed(root.sessionId, nameInput.text);
                    root.close();
                }
            }
        }
    }
}
