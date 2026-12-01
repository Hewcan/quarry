pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import Quarry.Controls

// A field whose text has to equal `expected` before a destructive button turns on, with a line
// under it that says whether it matches. The comparison is exact (case and spaces count), and
// the line says so, so a disabled button is never a mystery (UX.md section 2).
ColumnLayout {
    id: root

    // What has to be typed. Empty never matches.
    property string expected: ""
    property string accessibleName: ""
    // What the button waits for, e.g. "Save stays disabled until the name matches."
    property string pendingText: qsTr("The button stays enabled only when the text matches exactly, capitals included.")
    property string matchText: qsTr("The name matches.")
    property alias text: field.text
    property alias field: field
    // For callers whose backend ignores spaces around the text; the line then says so too.
    property bool trimmed: false
    readonly property bool matches: expected !== "" && (trimmed ? field.text.trim() : field.text) === expected

    signal accepted

    function clear() {
        field.text = "";
    }

    spacing: Theme.spacing

    QTextField {
        id: field

        Layout.fillWidth: true
        accessibleName: root.accessibleName
        placeholderText: root.expected
        onAccepted: root.accepted()

        Accessible.description: root.matches ? root.matchText : root.pendingText
    }

    Text {
        Layout.fillWidth: true
        text: root.matches ? root.matchText : root.pendingText
        font.pointSize: Theme.fontSize
        color: Theme.fgMuted
        wrapMode: Text.WordWrap
    }
}
