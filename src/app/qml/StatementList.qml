pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Quarry.Controls

// The statements that are about to run, exactly as they are sent, for the previews that come before
// a change. The model is a list of {number, row ("" = nothing to add), sql, parameters:
// [{number, text}]}. It takes the focus so they can be read with the arrow keys.
ListView {
    id: root

    function describe(item) {
        let text = item.row !== "" ? qsTr("Statement %1, %2: %3").arg(item.number).arg(item.row).arg(item.sql) : qsTr("Statement %1: %2").arg(item.number).arg(item.sql);
        for (const p of item.parameters)
            text += ". " + qsTr("Parameter %1 = %2").arg(p.number).arg(p.text);
        return text;
    }

    clip: true
    spacing: Theme.spacing * 3
    activeFocusOnTab: true
    boundsBehavior: Flickable.StopAtBounds

    T.ScrollBar.vertical: QScrollBar {
        id: listBar
    }

    Accessible.role: Accessible.List
    Accessible.name: qsTr("Statements to run")
    Accessible.focusable: true

    delegate: ColumnLayout {
        id: entry

        required property var modelData

        width: Math.max(0, root.width - listBar.width)
        spacing: Theme.spacing

        Accessible.role: Accessible.ListItem
        Accessible.name: root.describe(entry.modelData)

        Text {
            Layout.fillWidth: true
            text: entry.modelData.row !== "" ? qsTr("Statement %1, %2").arg(entry.modelData.number).arg(entry.modelData.row) : qsTr("Statement %1").arg(entry.modelData.number)
            font.pointSize: Theme.fontSize
            font.bold: true
            color: Theme.fgDefault
            Accessible.ignored: true
        }

        Text {
            Layout.fillWidth: true
            text: entry.modelData.sql
            textFormat: Text.PlainText
            font.family: Theme.monoFontFamily
            font.pointSize: Theme.fontSize
            color: Theme.fgDefault
            wrapMode: Text.WrapAnywhere
            Accessible.ignored: true
        }

        Repeater {
            model: entry.modelData.parameters

            Text {
                required property var modelData

                Layout.fillWidth: true
                text: qsTr("Parameter %1 = %2").arg(modelData.number).arg(modelData.text)
                textFormat: Text.PlainText
                font.family: Theme.monoFontFamily
                font.pointSize: Theme.fontSize
                color: Theme.fgMuted
                wrapMode: Text.WrapAnywhere
                Accessible.ignored: true
            }
        }
    }

    FocusRing {
        shown: root.activeFocus
        inset: true
    }
}
