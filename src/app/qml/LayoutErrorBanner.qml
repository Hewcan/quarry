pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import Quarry.Controls

// The layout file has an error: the last valid layout stays in force, and this says what is
// wrong and where. It goes away when the file is saved without errors, or on Dismiss.
Rectangle {
    id: root

    visible: LayoutConfig.hasError
    color: Theme.bgRaised
    implicitHeight: row.implicitHeight + Theme.spacing * 2

    Accessible.role: Accessible.AlertMessage
    Accessible.name: qsTr("Layout file error: %1").arg(LayoutConfig.error)

    // Announced once per new error, so a screen reader hears it without moving focus.
    Connections {
        target: LayoutConfig

        function onErrorChanged() {
            if (LayoutConfig.hasError)
                root.Accessible.announce(qsTr("Layout file error. The previous layout is kept. %1").arg(LayoutConfig.error), Accessible.Assertive);
        }
    }

    Rectangle {
        anchors.bottom: parent.bottom
        width: parent.width
        height: Theme.borderWidth
        color: Theme.danger
    }

    RowLayout {
        id: row

        anchors.fill: parent
        anchors.margins: Theme.spacing
        spacing: Theme.spacing

        Icon {
            text: Icons.circleAlert
            color: Theme.danger
        }

        Text {
            Layout.fillWidth: true
            text: qsTr("The layout file has an error and was not applied; the previous layout is kept. %1").arg(LayoutConfig.error)
            font.pointSize: Theme.fontSize
            color: Theme.fgDefault
            wrapMode: Text.WordWrap
        }

        QButton {
            text: qsTr("Dismiss")
            onClicked: LayoutConfig.dismissError()
        }
    }
}
