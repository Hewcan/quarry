import QtQuick
import Quarry.Controls

// A thin rule between groups of buttons; decoration only.
Item {
    implicitWidth: Theme.spacing * 2 + 1
    implicitHeight: Theme.controlHeight

    Rectangle {
        anchors.centerIn: parent
        width: 1
        height: parent.height * 0.6
        color: Theme.borderStrong
    }
}
