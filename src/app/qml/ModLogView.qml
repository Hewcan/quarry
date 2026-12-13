pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Quarry.Controls

// The log lines of the mods (ModLogModel): time, mod, level in words and the text. It stays at the
// newest line while new ones arrive, unless the user has scrolled up. Tab reaches the list; Up,
// Down, Page Up, Page Down, Home and End read it.
Item {
    id: root

    required property var log // ModLogModel

    readonly property alias lines: list
    readonly property Item defaultFocus: list

    implicitHeight: Theme.controlHeight * 8

    function glyphOf(level) {
        return level === 2 ? Icons.circleAlert : level === 1 ? Icons.triangleAlert : Icons.info;
    }

    function colorOf(level) {
        return level === 2 ? Theme.danger : level === 1 ? Theme.warning : Theme.fgMuted;
    }

    Rectangle {
        anchors.fill: parent
        radius: Theme.radius
        color: Theme.bgSurface
        border.width: Theme.borderWidth
        border.color: Theme.borderDefault
    }

    ListView {
        id: list

        // Whether the view was at the end when rows were about to arrive: then it follows them.
        property bool followEnd: true

        anchors.fill: parent
        anchors.margins: Theme.borderWidth
        visible: root.log.count > 0
        clip: true
        model: root.log
        activeFocusOnTab: true
        keyNavigationEnabled: true
        boundsBehavior: Flickable.StopAtBounds
        onCurrentIndexChanged: positionViewAtIndex(currentIndex, ListView.Contain)

        Accessible.role: Accessible.List
        Accessible.name: qsTr("Mod log")
        Accessible.description: qsTr("%1 lines").arg(root.log.count)
        Accessible.focusable: true

        T.ScrollBar.vertical: QScrollBar {}

        Keys.onPressed: event => {
            if (event.key === Qt.Key_Home || event.key === Qt.Key_End) {
                list.currentIndex = event.key === Qt.Key_Home ? 0 : list.count - 1;
                event.accepted = true;
            } else if (event.key === Qt.Key_PageUp || event.key === Qt.Key_PageDown) {
                const step = Math.max(1, Math.floor(list.height / Theme.controlHeight) - 1);
                list.currentIndex = Math.max(0, Math.min(list.count - 1, list.currentIndex + (event.key === Qt.Key_PageUp ? -step : step)));
                event.accepted = true;
            }
        }

        Connections {
            target: root.log

            function onRowsAboutToBeInserted() {
                list.followEnd = list.atYEnd;
            }

            function onRowsInserted() {
                if (list.followEnd)
                    Qt.callLater(list.positionViewAtEnd);
            }

            function onModelReset() {
                list.followEnd = true;
                Qt.callLater(list.positionViewAtEnd);
            }
        }

        delegate: Item {
            id: entry

            required property int index
            required property string time
            required property string modName
            required property int level
            required property string levelText
            required property string text
            required property string line
            readonly property bool current: ListView.isCurrentItem

            width: ListView.view.width
            implicitHeight: Math.max(Theme.controlHeight, content.implicitHeight + Theme.spacing * 2)

            Accessible.role: Accessible.ListItem
            Accessible.name: entry.line
            Accessible.selected: current
            Accessible.focusable: true

            Rectangle {
                anchors.fill: parent
                color: entry.current ? Theme.selectionBg : Qt.alpha(Theme.bgSurface, 0)
            }

            RowLayout {
                id: content

                anchors.fill: parent
                anchors.margins: Theme.spacing
                spacing: Theme.spacing

                // The level is also written as a word in the line, never only the icon and color.
                Icon {
                    Layout.alignment: Qt.AlignTop
                    text: root.glyphOf(entry.level)
                    color: entry.current ? Theme.selectionFg : root.colorOf(entry.level)
                }

                Text {
                    Layout.alignment: Qt.AlignTop
                    text: entry.time
                    font.family: Theme.monoFontFamily
                    font.pointSize: Theme.fontSize
                    color: entry.current ? Theme.selectionFg : Theme.fgMuted
                    Accessible.ignored: true
                }

                Text {
                    Layout.fillWidth: true
                    text: entry.modName + " · " + entry.levelText + ": " + entry.text
                    font.pointSize: Theme.fontSize
                    color: entry.current ? Theme.selectionFg : Theme.fgDefault
                    wrapMode: Text.WrapAnywhere
                    Accessible.ignored: true
                }
            }

            TapHandler {
                onTapped: {
                    list.currentIndex = entry.index;
                    list.forceActiveFocus(Qt.MouseFocusReason);
                }
            }
        }

        FocusRing {
            shown: list.activeFocus
            inset: true
        }
    }

    Text {
        anchors.fill: parent
        anchors.margins: Theme.spacing * 2
        visible: root.log.count === 0
        text: qsTr("No log lines yet. What a mod writes with quarry.log or console.log appears here, and so do its errors.")
        font.pointSize: Theme.fontSize
        color: Theme.fgMuted
        wrapMode: Text.WordWrap
        verticalAlignment: Text.AlignVCenter
        horizontalAlignment: Text.AlignHCenter
        Accessible.role: Accessible.StaticText
        Accessible.name: text
    }
}
