pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import Quarry.Controls

// Reinforced confirmation (UX.md 1.5) before data files are imported into a production
// connection: like ApplyConfirmDialog, the connection name has to be typed exactly.
QDialog {
    id: root

    property string connectionId: ""
    property string connectionName: ""
    readonly property alias nameField: nameInput.field
    readonly property alias cancelButton: cancelBtn
    readonly property alias confirmButton: confirmBtn
    readonly property string message: qsTr("New tables will be written to the production database “%1”.").arg(connectionName) + " " + qsTr("Type the connection name to confirm.")

    signal confirmed(string connectionId, string typedName)

    function openFor(id, name) {
        connectionId = id;
        connectionName = name;
        open();
    }

    function confirm() {
        if (!nameInput.matches)
            return;
        confirmed(connectionId, nameInput.text);
        close();
    }

    title: qsTr("Import into production?")
    accessibleDescription: message
    width: Math.min(implicitWidth, parent.width - Theme.controlHeight)

    onAboutToShow: nameInput.text = ""
    onOpened: nameInput.field.forceActiveFocus(Qt.TabFocusReason)

    contentItem: ColumnLayout {
        spacing: Theme.spacing * 3

        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.spacing * 2

            Text {
                text: qsTr("Connection: %1").arg(root.connectionName)
                font.pointSize: Theme.fontSize
                font.bold: true
                color: Theme.fgDefault
            }

            ProductionBadge {}
        }

        Text {
            Layout.fillWidth: true
            Layout.preferredWidth: Theme.controlHeight * 18
            text: root.message
            font.pointSize: Theme.fontSize
            color: Theme.fgDefault
            wrapMode: Text.WordWrap
        }

        TypeToConfirm {
            id: nameInput

            Layout.fillWidth: true
            expected: root.connectionName
            accessibleName: qsTr("Type the connection name “%1” to confirm").arg(root.connectionName)
            pendingText: qsTr("Import stays disabled until the name matches exactly, capitals included.")
            onAccepted: root.confirm()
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
                id: confirmBtn

                text: qsTr("Import into production")
                variant: "danger"
                enabled: nameInput.matches
                Accessible.description: enabled ? "" : qsTr("Type the connection name to enable Import into production")
                onClicked: root.confirm()
            }
        }
    }
}
