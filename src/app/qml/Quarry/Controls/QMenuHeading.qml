import QtQuick

// A section title inside a menu. Not a disabled item: it is plain text, takes no focus and is
// read as static text, not as "unavailable".
Item {
    id: control

    property string text: ""
    // Same sizing contract as QMenuItem, so QMenu fits itself to the heading too.
    readonly property real titleWidth: label.implicitWidth
    readonly property real accessoryWidth: 0
    readonly property real spacing: 0
    readonly property real leftPadding: Theme.spacing * 2
    readonly property real rightPadding: Theme.spacing * 2

    implicitWidth: label.implicitWidth + leftPadding + rightPadding
    implicitHeight: label.implicitHeight + Theme.spacing * 2
    width: parent ? parent.width : implicitWidth

    Accessible.role: Accessible.StaticText
    Accessible.name: text

    Text {
        id: label

        anchors.left: parent.left
        anchors.right: parent.right
        anchors.leftMargin: control.leftPadding
        anchors.rightMargin: control.rightPadding
        anchors.verticalCenter: parent.verticalCenter
        text: control.text
        font.pointSize: Theme.fontSize
        font.bold: true
        color: Theme.fgMuted
        elide: Text.ElideRight
    }
}
