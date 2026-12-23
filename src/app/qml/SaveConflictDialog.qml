pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import Quarry.Controls

// Asks before overwriting a .sql file that changed on disk since the tab read or wrote it. The
// destructive button is never the default; the focus starts on Cancel.
QDialog {
    id: root

    property string tabId: ""
    property string fileName: ""
    readonly property alias cancelButton: cancelBtn
    readonly property alias overwriteButton: overwriteBtn
    readonly property string message: qsTr("“%1” was changed by another program since it was opened. Overwrite it with the text of this tab?").arg(fileName)

    signal overwriteConfirmed(string tabId)

    function openFor(id, name) {
        tabId = id;
        fileName = name;
        open();
    }

    title: qsTr("The file has changed")
    accessibleDescription: message
    width: Math.min(implicitWidth, parent.width - Theme.controlHeight)

    onOpened: cancelBtn.forceActiveFocus(Qt.TabFocusReason)

    contentItem: ColumnLayout {
        spacing: Theme.spacing * 3

        Text {
            Layout.fillWidth: true
            Layout.preferredWidth: Theme.controlHeight * 16
            text: root.message
            font.pointSize: Theme.fontSize
            color: Theme.fgDefault
            wrapMode: Text.WordWrap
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
                id: overwriteBtn

                text: qsTr("Overwrite")
                variant: "danger"
                onClicked: {
                    root.overwriteConfirmed(root.tabId);
                    root.close();
                }
            }
        }
    }
}
