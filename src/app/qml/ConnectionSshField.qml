pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Quarry.Controls

// One text field of the SSH tunnel section: label, edit (optionally with Browse…) and its error.
// Split from ConnectionDialog.qml; `dialog` is the dialog it belongs to.
ColumnLayout {
    id: sf

    // The ConnectionDialog this part belongs to.
    required property QDialog dialog

    property string label: ""
    property string value: ""
    property string error: ""
    property bool isRequired: true
    property bool browse: false
    property int inputHints: Qt.ImhNone
    property bool touched: false
    readonly property string shownError: touched || dialog.showFieldErrors ? error : ""
    readonly property alias input: edit

    signal valueEdited(string text)
    signal browseRequested

    Layout.fillWidth: true
    spacing: Theme.spacing

    onShownErrorChanged: {
        if (shownError !== "")
            dialog.announce(label + ": " + shownError, false);
    }

    Text {
        Layout.fillWidth: true
        text: sf.isRequired ? qsTr("%1 *").arg(sf.label) : sf.label
        font.pointSize: Theme.fontSize
        color: Theme.fgDefault
        wrapMode: Text.WordWrap
    }

    RowLayout {
        Layout.fillWidth: true
        spacing: Theme.spacing

        QTextField {
            id: edit

            Layout.fillWidth: true
            text: sf.value
            accessibleName: sf.label
            inputMethodHints: sf.inputHints
            onTextEdited: sf.valueEdited(text)
            onEditingFinished: sf.touched = true
            onAccepted: dialog.submit()

            Accessible.description: [sf.isRequired ? qsTr("Required") : "", sf.shownError].filter(t => t !== "").join(". ")
        }

        QButton {
            visible: sf.browse
            text: qsTr("Browse…")
            onClicked: sf.browseRequested()

            Accessible.name: qsTr("Browse… (%1)").arg(sf.label)
        }
    }

    RowLayout {
        Layout.fillWidth: true
        visible: sf.shownError !== ""
        spacing: Theme.spacing

        Icon {
            text: Icons.circleAlert
            color: Theme.danger
        }

        Text {
            Layout.fillWidth: true
            text: sf.shownError
            font.pointSize: Theme.fontSize
            color: Theme.danger
            wrapMode: Text.WordWrap
        }
    }
}
