pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Quarry.Controls

// One field of the connection form, built from the descriptor the engine gives (ConnectionController.form).
// Split from ConnectionDialog.qml; `dialog` is the dialog it belongs to.
ColumnLayout {
    id: field

    // The ConnectionDialog this part belongs to.
    required property QDialog dialog

    required property int index
    required property string key
    required property string label
    required property string kind
    required property bool isRequired
    required property bool isAdvanced
    required property var enumValues
    required property var value
    required property string error
    required property bool isReadOnly
    property bool advancedSection: false
    property bool touched: false
    readonly property string shownError: touched || dialog.showFieldErrors ? error : ""

    function setValue(v) {
        dialog.connections.form.setValue(index, v);
        dialog.edited();
    }

    // The server ("host", or "server" in SQL Server) and its port share a row; everything else
    // takes the whole width.
    Layout.fillWidth: key !== "port"
    Layout.preferredWidth: key === "port" ? Theme.controlHeight * 4 : -1
    Layout.columnSpan: key === "host" || key === "server" || key === "port" ? 1 : 2
    Layout.alignment: Qt.AlignTop
    visible: isAdvanced === advancedSection && (!advancedSection || dialog.advancedOpen)
    spacing: Theme.spacing

    onShownErrorChanged: {
        if (shownError !== "")
            dialog.announce(label + ": " + shownError, false);
    }

    Text {
        Layout.fillWidth: true
        visible: field.kind !== "bool"
        text: field.isRequired ? qsTr("%1 *").arg(field.label) : field.label
        font.pointSize: Theme.fontSize
        color: Theme.fgDefault
        wrapMode: Text.WordWrap
    }

    RowLayout {
        Layout.fillWidth: true
        visible: field.kind === "text" || field.kind === "number" || field.kind === "path"
        spacing: Theme.spacing

        QTextField {
            id: edit

            Layout.fillWidth: true
            text: String(field.value)
            readOnly: field.isReadOnly
            accessibleName: field.label
            inputMethodHints: field.kind === "number" ? Qt.ImhDigitsOnly : Qt.ImhNone
            onTextEdited: field.setValue(text)
            onEditingFinished: field.touched = true
            onAccepted: dialog.submit()

            Accessible.description: [field.isRequired ? qsTr("Required") : "", field.isReadOnly ? qsTr("Set by the URL") : "", field.shownError].filter(s => s !== "").join(". ")
        }

        QButton {
            visible: field.kind === "path"
            text: qsTr("Browse…")
            onClicked: dialog.pickFile(field.index)

            Accessible.name: qsTr("Browse… (%1)").arg(field.label)
        }
    }

    QComboBox {
        Layout.fillWidth: true
        visible: field.kind === "enum"
        accessibleName: field.label
        model: field.enumValues
        currentIndex: field.enumValues.indexOf(field.value)
        onActivated: i => field.setValue(field.enumValues[i])
    }

    QCheckBox {
        Layout.fillWidth: true
        visible: field.kind === "bool"
        text: field.label
        checked: field.value === true
        onToggled: field.setValue(checked)
    }

    RowLayout {
        Layout.fillWidth: true
        visible: field.shownError !== ""
        spacing: Theme.spacing

        Icon {
            text: Icons.circleAlert
            color: Theme.danger
        }

        Text {
            Layout.fillWidth: true
            text: field.shownError
            font.pointSize: Theme.fontSize
            color: Theme.danger
            wrapMode: Text.WordWrap
        }
    }
}
