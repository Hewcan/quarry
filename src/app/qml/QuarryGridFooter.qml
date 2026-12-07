pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Quarry.Controls

// The footer of QuarryGrid: the row counter, the loading notices and "Fetch all". Split from
// QuarryGrid.qml; `grid` is the grid it belongs to.
Rectangle {
    // The Quarry grid this part belongs to.
    required property Item grid

    readonly property alias fetchButton: fetchButton
    readonly property alias reloadingText: reloadingText

    Layout.fillWidth: true
    implicitHeight: footer.implicitHeight + Theme.spacing * 2
    color: Theme.bgSurface

    Rectangle {
        width: parent.width
        height: 1
        color: Theme.borderDefault
    }

    RowLayout {
        id: footer

        anchors.left: parent.left
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        anchors.leftMargin: Theme.spacing * 2
        anchors.rightMargin: Theme.spacing * 2
        spacing: Theme.spacing * 2

        // The table is being read again: icon and words, never the dimming of the rows alone.
        RowLayout {
            visible: grid.reloading
            spacing: Theme.spacing

            Icon {
                id: reloadingIcon

                text: Icons.loaderCircle

                RotationAnimator on rotation {
                    running: grid.reloading && Theme.animationDuration > 0
                    from: 0
                    to: 360
                    duration: 1000
                    loops: Animation.Infinite
                }
            }

            Text {
                id: reloadingText

                text: qsTr("Reloading…")
                font.pointSize: Theme.fontSize
                font.bold: true
                color: Theme.fgDefault

                Accessible.role: Accessible.StaticText
                Accessible.name: text
            }
        }

        Text {
            id: counter

            Layout.fillWidth: true
            text: grid.notice !== "" ? grid.notice : grid.counterText
            font.pointSize: Theme.fontSize
            color: Theme.fgDefault
            elide: Text.ElideRight

            Accessible.role: Accessible.StaticText
            Accessible.name: text
        }

        QButton {
            id: fetchButton

            // A data tab has its own "Fetch all" in the toolbar (DataTab).
            visible: !grid.edits && (grid.results.moreAvailable || grid.results.fetchingAll)
            text: grid.results.fetchingAll ? qsTr("Stop fetching") : qsTr("Fetch all")
            onClicked: {
                if (grid.results.fetchingAll)
                    grid.results.cancelFetchAll();
                else
                    grid.results.fetchAll();
            }
        }
    }
}
