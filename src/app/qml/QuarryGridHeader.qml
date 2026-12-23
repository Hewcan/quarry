pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Quarry.Controls

// The column header strip of QuarryGrid: titles, sort marks, the column menu, resize edges and the
// header's own tab stop. Split from QuarryGrid.qml; `grid` is the grid it belongs to.
Rectangle {
    id: headerClip

    // The Quarry grid this part belongs to.
    required property Item grid

    readonly property alias corner: corner
    readonly property alias headerFiller: headerFiller
    readonly property alias headerFocus: headerFocus
    readonly property alias headerRow: headerRow

    color: Theme.borderDefault

    Layout.fillWidth: true
    implicitHeight: grid.rowHeight
    clip: true
    visible: grid.results.columns > 0

    Rectangle {
        anchors.bottom: parent.bottom
        width: parent.width
        height: 1
        z: 1
        color: Theme.borderStrong
    }

    // One tab stop for the whole header when it sorts (data tabs): Left / Right choose a
    // column, Enter or Space sorts by it, Down goes to the cells.
    Item {
        id: headerFocus

        anchors.fill: parent
        z: 2
        activeFocusOnTab: grid.sortable
        Accessible.role: Accessible.Button
        Accessible.name: qsTr("Column headers")
        Accessible.description: qsTr("Left and Right choose a column, Enter or Space sorts by it, Down goes to the cells.")
        Accessible.focusable: true

        function show() {
            grid.tableView.positionViewAtColumn(grid.headerColumn, TableView.Contain);
            grid.announceHeader();
        }

        onActiveFocusChanged: {
            if (activeFocus) {
                grid.headerColumn = grid.clamp(grid.currentColumn, 0, grid.results.columns - 1);
                show();
            }
        }

        Keys.onPressed: event => {
            const last = grid.results.columns - 1;
            event.accepted = true;
            switch (event.key) {
            case Qt.Key_Left:
                grid.headerColumn = grid.clamp(grid.headerColumn - 1, 0, last);
                show();
                break;
            case Qt.Key_Right:
                grid.headerColumn = grid.clamp(grid.headerColumn + 1, 0, last);
                show();
                break;
            case Qt.Key_Home:
                grid.headerColumn = 0;
                show();
                break;
            case Qt.Key_End:
                grid.headerColumn = Math.max(0, last);
                show();
                break;
            case Qt.Key_Return:
            case Qt.Key_Enter:
            case Qt.Key_Space:
                grid.selectColumn(grid.headerColumn);
                break;
            case Qt.Key_Menu:
                grid.columnMenuRequested(grid.headerColumn, headerRepeater.itemAt(grid.headerColumn));
                break;
            case Qt.Key_Down:
                if ((event.modifiers & Qt.AltModifier) !== 0)
                    grid.columnMenuRequested(grid.headerColumn, headerRepeater.itemAt(grid.headerColumn));
                else
                    grid.body.forceActiveFocus(Qt.TabFocusReason);
                break;
            default:
                event.accepted = false;
            }
        }
    }

    // The corner between the row numbers and the column names: selects everything.
    Rectangle {
        id: corner

        z: 3
        width: grid.rowNumberWidth
        height: grid.rowHeight
        color: grid.rowCount > 0 && grid.selectedCells === grid.rowCount * grid.results.columns ? Theme.selectionBg : Theme.bgRaised
        Accessible.ignored: true

        Icon {
            anchors.centerIn: parent
            Accessible.ignored: true
            text: Icons.table
            color: parent.color === Theme.selectionBg ? Theme.selectionFg : Theme.fgMuted
        }

        TapHandler {
            onTapped: {
                grid.body.forceActiveFocus(Qt.MouseFocusReason);
                grid.selectAll();
            }
        }

        HoverHandler {
            id: cornerHover
        }

        QToolTip {
            visible: cornerHover.hovered
            delay: 700
            text: qsTr("Select all")
        }
    }

    // The header strip goes on to the right edge past the last column: an empty cell, not
    // data (see "Filler cells").
    Rectangle {
        id: headerFiller

        x: grid.filler.endX
        width: Math.max(0, headerClip.width - x)
        height: grid.rowHeight
        visible: width > 0
        color: Theme.bgRaised
        Accessible.ignored: true
    }

    Row {
        id: headerRow

        spacing: 1

        x: grid.rowNumberWidth - grid.tableView.contentX

        Repeater {
            id: headerRepeater

            model: grid.results.columns

            delegate: Rectangle {
                id: head

                required property int index
                readonly property string columnTitle: grid.results.columnName(index)
                readonly property string typeTitle: grid.results.nativeType(index)
                readonly property string typeKind: grid.results.columnTypeKind(index)
                readonly property var sortInfo: grid.sortInfoOf(head.columnTitle)
                readonly property bool sorted: sortInfo !== null
                readonly property bool filtered: grid.sortable && grid.columnHasFilter(head.columnTitle)
                readonly property alias menuTrigger: menuTrigger

                width: grid.widthOf(index)
                height: grid.rowHeight
                color: grid.selection.left <= index && index <= grid.selection.right && grid.selection.top === 0 && grid.selection.bottom === grid.rowCount - 1 && grid.rowCount > 0 ? Theme.selectionBg : Theme.bgRaised

                // The header is not in the accessibility tree as a focusable thing: the
                // header focus item speaks for it. Name and description are here for the
                // tools that read the cell and for the tests.
                Accessible.role: Accessible.ColumnHeader
                Accessible.name: head.columnTitle
                Accessible.description: !grid.sortable ? "" : !head.sorted ? qsTr("not sorted") : head.sortInfo.descending ? qsTr("sorted descending") : qsTr("sorted ascending")

                ColumnTypeBadge {
                    id: typeBadge

                    anchors.left: parent.left
                    anchors.leftMargin: Theme.spacing + (head.index === 0 ? grid.gutterWidth : 0)
                    anchors.verticalCenter: parent.verticalCenter
                    kind: head.typeKind
                    badgeColor: head.color === Theme.selectionBg ? Theme.selectionFg : Theme.fgMuted
                }

                Text {
                    anchors.top: parent.top
                    anchors.bottom: parent.bottom
                    anchors.left: typeBadge.visible ? typeBadge.right : parent.left
                    anchors.leftMargin: typeBadge.visible ? Theme.spacing : Theme.spacing + (head.index === 0 ? grid.gutterWidth : 0)
                    anchors.right: sortMarkRow.visible ? sortMarkRow.left : (menuTrigger.visible ? menuTrigger.left : edge.left)
                    anchors.rightMargin: Theme.spacing
                    Accessible.ignored: true
                    verticalAlignment: Text.AlignVCenter
                    elide: Text.ElideRight
                    textFormat: Text.PlainText
                    text: head.columnTitle
                    font.pointSize: Theme.fontSize
                    font.bold: true
                    color: head.color === Theme.selectionBg ? Theme.selectionFg : Theme.fgDefault
                }

                // The order of the column: an arrow (plus priority number for multi-sort),
                // and its words in the description.
                Row {
                    id: sortMarkRow

                    visible: head.sorted
                    anchors.right: menuTrigger.visible ? menuTrigger.left : edge.left
                    anchors.rightMargin: Theme.spacing / 2
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 2
                    Accessible.ignored: true

                    Icon {
                        id: sortMark

                        anchors.verticalCenter: parent.verticalCenter
                        Accessible.ignored: true
                        text: head.sortInfo && head.sortInfo.descending ? Icons.arrowDown : Icons.arrowUp
                        color: head.color === Theme.selectionBg ? Theme.selectionFg : Theme.fgDefault
                    }

                    Text {
                        visible: head.sortInfo !== null && head.sortInfo.multiple
                        anchors.verticalCenter: parent.verticalCenter
                        Accessible.ignored: true
                        text: head.sortInfo ? String(head.sortInfo.order) : ""
                        font.pointSize: Math.max(7, Theme.fontSize * 0.78)
                        font.bold: true
                        color: head.color === Theme.selectionBg ? Theme.selectionFg : Theme.fgMuted
                    }
                }

                // Downward triangle button: opens the column sort/filter context menu.
                Rectangle {
                    id: menuTrigger

                    visible: grid.sortable
                    anchors.right: edge.left
                    anchors.verticalCenter: parent.verticalCenter
                    width: Math.round(Theme.controlHeight * 0.68)
                    height: parent.height - 2
                    radius: Theme.radius
                    color: menuMouse.containsMouse ? Theme.bgHover : "transparent"
                    Accessible.ignored: true

                    Icon {
                        anchors.centerIn: parent
                        Accessible.ignored: true
                        text: Icons.triangle
                        rotation: 180
                        font.pointSize: Math.max(7, Theme.fontSize * 0.62)
                        color: head.filtered ? Theme.accent : (head.color === Theme.selectionBg ? Theme.selectionFg : Theme.fgMuted)
                    }

                    MouseArea {
                        id: menuMouse

                        anchors.fill: parent
                        hoverEnabled: true
                        acceptedButtons: Qt.LeftButton
                        cursorShape: Qt.PointingHandCursor
                        preventStealing: true
                        onClicked: grid.columnMenuRequested(head.index, menuTrigger)
                    }
                }

                // The keyboard focus of the header (see headerFocus).
                Rectangle {
                    anchors.fill: parent
                    color: "transparent"
                    visible: headerFocus.activeFocus && head.index === grid.headerColumn
                    border.width: Theme.focusRingWidth
                    border.color: Theme.focusRing
                }

                HoverHandler {
                    id: hover
                }

                TapHandler {
                    onTapped: {
                        grid.body.forceActiveFocus(Qt.MouseFocusReason);
                        // A press or a drag on the edge resizes the column: it is not a click on the title.
                        // Sorting lives in the column menu: a click selects the column.
                        if (Date.now() - grid.lastResizeAt >= 400)
                            grid.selectColumn(head.index);
                    }
                }

                DragHandler {
                    property point last: Qt.point(0, 0)

                    target: null
                    enabled: grid.sortable
                    onCentroidChanged: {
                        if (!active)
                            return;
                        last = centroid.scenePosition;
                        grid.columnDragged(head.columnTitle, last);
                    }
                    onActiveChanged: {
                        if (!active)
                            grid.columnDropped(last);
                    }
                }

                QToolTip {
                    visible: hover.hovered && head.typeTitle !== ""
                    delay: 700
                    text: head.columnTitle + " (" + head.typeTitle + ")"
                }

                // The edge: drag to resize (Alt+Shift+Left / Right does it from the keyboard).
                MouseArea {
                    id: edge

                    property real startX: 0
                    property real startWidth: 0

                    anchors.right: parent.right
                    width: Theme.spacing * 2
                    height: parent.height
                    acceptedButtons: Qt.LeftButton
                    cursorShape: Qt.SplitHCursor
                    preventStealing: true
                    onPressed: mouse => {
                        grid.lastResizeAt = Date.now();
                        startX = mapToItem(null, mouse.x, 0).x;
                        startWidth = head.width;
                    }
                    onPositionChanged: mouse => {
                        if (pressed) {
                            grid.lastResizeAt = Date.now();
                            grid.setWidth(head.index, startWidth + mapToItem(null, mouse.x, 0).x - startX);
                        }
                    }
                    onReleased: grid.lastResizeAt = Date.now()
                }
            }
        }
    }
}
