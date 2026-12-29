pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Quarry.Controls

// Asks for the values of the `:name` and `${name}` variables of what is about to run, with the last
// ones given in the tab already written. Enter runs from any field; Esc or Cancel runs nothing.
QDialog {
    id: root

    property string tabId: ""
    property var variables: [] // [{name, value}]
    // Set when the user chose Run, so closing does not count as declining.
    property bool answered: false
    readonly property alias cancelButton: cancelBtn
    readonly property alias runButton: runBtn
    readonly property string hint: qsTr("Numbers, true, false and NULL are sent as such, and anything else as text. Put a value in single quotes to send it as text: '42'. An empty field is an empty text.")

    signal submitted(string tabId, var values)
    signal declined(string tabId)

    function openFor(request) {
        tabId = request.tabId;
        variables = request.variables;
        open();
    }

    // The field of the variable at `index`.
    function fieldAt(index) {
        return (fields.itemAt(index) as VariableRow)?.field ?? null;
    }

    function submit() {
        answered = true;
        close();
    }

    // Keeps the focused field inside the scrolled area.
    function reveal(row) {
        if (row.y < flick.contentY)
            flick.contentY = row.y;
        else if (row.y + row.height > flick.contentY + flick.height)
            flick.contentY = row.y + row.height - flick.height;
    }

    title: qsTr("Values of the variables")
    accessibleDescription: hint
    width: Math.min(implicitWidth, parent.width - Theme.controlHeight)

    onAboutToShow: answered = false
    onOpened: {
        const first = fieldAt(0);
        first.forceActiveFocus(Qt.TabFocusReason);
        first.selectAll();
    }
    // Not in submit(): the confirmation that may open next must find the focus back in the editor.
    onClosed: {
        if (!answered) {
            declined(tabId);
            return;
        }
        const values = {};
        for (let i = 0; i < variables.length; ++i)
            values[variables[i].name] = fieldAt(i).text;
        submitted(tabId, values);
    }

    component VariableRow: ColumnLayout {
        id: row

        required property var modelData
        readonly property alias field: valueField

        Layout.fillWidth: true
        spacing: Theme.spacing

        Text {
            Layout.fillWidth: true
            text: row.modelData.name
            font.family: Theme.monoFontFamily
            font.pointSize: Theme.fontSize
            font.bold: true
            color: Theme.fgDefault
            wrapMode: Text.WrapAnywhere
        }

        QTextField {
            id: valueField

            Layout.fillWidth: true
            text: row.modelData.value
            accessibleName: qsTr("Value of %1").arg(row.modelData.name)
            onAccepted: root.submit()
            onActiveFocusChanged: {
                if (activeFocus)
                    root.reveal(row);
            }
        }
    }

    contentItem: ColumnLayout {
        spacing: Theme.spacing * 3

        Text {
            Layout.fillWidth: true
            Layout.preferredWidth: Theme.controlHeight * 16
            text: root.hint
            font.pointSize: Theme.fontSize
            color: Theme.fgDefault
            wrapMode: Text.WordWrap
        }

        Flickable {
            id: flick

            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(form.implicitHeight, Theme.controlHeight * 8)
            contentWidth: width
            contentHeight: form.implicitHeight
            clip: true
            boundsBehavior: Flickable.StopAtBounds

            T.ScrollBar.vertical: QScrollBar {
                id: formBar
            }

            ColumnLayout {
                id: form

                width: flick.width - formBar.width
                spacing: Theme.spacing * 2

                Repeater {
                    id: fields

                    model: root.variables

                    VariableRow {}
                }
            }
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
                id: runBtn

                text: qsTr("Run")
                variant: "primary"
                onClicked: root.submit()
            }
        }
    }
}
