pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import Quarry.Controls

// The buttons of the dump and restore dialog: start, stop, back, close, copy the log and open the
// folder of the file. Split from DumpDialog.qml; `dialog` is the dialog it belongs to.
RowLayout {
    id: buttons

    // The DumpDialog this part belongs to.
    required property QDialog dialog

    readonly property alias actionBtn: actionBtn
    readonly property alias backBtn: backBtn
    readonly property alias cancelBtn: cancelBtn
    readonly property alias closeBtn: closeBtn
    readonly property alias copyLogBtn: copyLogBtn
    readonly property alias folderBtn: folderBtn
    readonly property alias stopBtn: stopBtn

    Layout.alignment: Qt.AlignRight
    spacing: Theme.spacing * 2

    QButton {
        id: cancelBtn

        visible: dialog.formShown
        text: qsTr("Cancel")
        onClicked: dialog.close()
    }

    QButton {
        id: actionBtn

        visible: dialog.formShown
        text: dialog.isDump ? qsTr("Dump") : qsTr("Restore")
        variant: dialog.isDump ? "primary" : "danger"
        enabled: dialog.canSubmit
        Accessible.description: dialog.disabledReason
        onClicked: dialog.submit()
    }

    QButton {
        id: copyLogBtn

        visible: !dialog.formShown && dialog.controller.log.length > 0
        text: qsTr("Copy log")
        iconGlyph: Icons.copy
        onClicked: {
            dialog.controller.copyLog();
            dialog.announce(qsTr("Log copied"), false);
        }
    }

    QButton {
        id: stopBtn

        visible: dialog.busy
        enabled: !dialog.controller.cancelling
        text: dialog.isDump ? qsTr("Cancel dump") : qsTr("Cancel restore")
        onClicked: dialog.controller.cancel()
    }

    QButton {
        id: folderBtn

        visible: dialog.stateName === "done" && dialog.isDump
        text: qsTr("Show in folder")
        iconGlyph: Icons.folderOpen
        onClicked: dialog.controller.showInFolder()
    }

    QButton {
        id: backBtn

        visible: dialog.stateName === "failed" || dialog.stateName === "cancelled"
        text: qsTr("Back")
        onClicked: {
            dialog.controller.reset();
            // A confirmation is for one restore.
            phraseField.text = "";
            nameField.text = "";
            Qt.callLater(() => dialog.pathField.forceActiveFocus(Qt.TabFocusReason));
        }
    }

    QButton {
        id: closeBtn

        visible: !dialog.formShown && !dialog.busy
        text: qsTr("Close")
        variant: dialog.stateName === "done" ? "primary" : "default"
        onClicked: dialog.close()
    }
}
