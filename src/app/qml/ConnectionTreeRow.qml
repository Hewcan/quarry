pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import Quarry.Controls

// One row of the connection tree: a connection, a folder or an object of its schema, with the
// expander, the icon, the name, the details and the pointer handlers. Split from ConnectionList.qml.
Item {
    id: node

    // The ConnectionList the row belongs to.
    required property Item list

    required property TreeView treeView
    required property bool isTreeNode
    required property bool expanded
    required property bool hasChildren
    required property int depth
    required property int row
    required property int column
    required property bool current
    required property string name
    // The name as the row shows it (a migration without its date prefix).
    required property string displayName
    required property string kind
    required property string detail
    required property string connectionId
    required property string providerName
    required property string summary
    required property var colorIndex
    required property string colorName
    required property var production
    required property bool connected
    required property int position
    required property int setSize
    required property string migrationState
    required property int batch
    required property int filterMatches
    required property int connectionColor
    required property string folderId

    readonly property bool isConnection: kind === "connection"
    // Folders of the object tree: the secondary text is how many items they hold.
    readonly property bool isFolder: kind === "folder" || kind.endsWith("Folder")
    readonly property bool isError: kind === "error"
    // A migration leaf: its state in words (also on the row, with an icon).
    readonly property string stateText: migrationState === "applied" ? (batch >= 0 ? qsTr("applied, batch %1").arg(batch) : qsTr("applied")) : migrationState === "orphan" ? (batch >= 0 ? qsTr("orphan: file missing, batch %1").arg(batch) : qsTr("orphan: file missing")) : migrationState === "pending" ? qsTr("pending") : ""
    readonly property string stateIcon: migrationState === "applied" ? Icons.circleCheck : migrationState === "orphan" ? Icons.fileX : Icons.clock
    readonly property bool isLoading: kind === "loading"
    readonly property bool expandable: isTreeNode && hasChildren
    readonly property bool hasColor: colorIndex !== undefined && colorIndex >= 0
    // The connection's color is the background of its row (and of its tabs).
    readonly property bool tinted: isConnection && hasColor
    // The rows inside a connection carry its color as a bar on their left edge.
    readonly property bool barred: !isConnection && connectionColor >= 0
    property bool detailsOpen: false
    readonly property int pendingMigrations: isConnection ? list.pendingOf(connectionId) : -1
    readonly property string pendingText: pendingMigrations > 0 ? qsTr("%n pending migration(s)", "", pendingMigrations) : ""
    readonly property color textColor: tinted ? tint.ink : current ? Theme.selectionFg : Theme.fgDefault
    readonly property color mutedColor: tinted ? tint.ink : current ? Theme.selectionFg : Theme.fgMuted
    // The secondary line of a connection: the file or the database, not the engine.
    readonly property string connectionDetail: summary !== name ? summary : ""

    function toggleDetails() {
        detailsOpen = !detailsOpen;
    }

    function copyDetails() {
        clipboard.selectAll();
        clipboard.copy();
        clipboard.deselect();
    }

    function iconFor(k) {
        switch (k) {
        case "connection":
        case "database":
            return Icons.database;
        case "schema":
            return Icons.layers;
        case "folder":
        case "connectionFolder":
        case "otherFolder":
            return expanded ? Icons.folderOpen : Icons.folder;
        case "databasesFolder":
            return Icons.database;
        case "usersFolder":
            return Icons.users;
        case "tablesFolder":
            return Icons.table;
        case "viewsFolder":
            return Icons.eye;
        case "indexesFolder":
            return Icons.listTree;
        case "sequencesFolder":
        case "sequence":
            return Icons.arrowUpNarrowWide;
        case "functionsFolder":
        case "proceduresFolder":
            return Icons.squareFunction;
        case "triggersFolder":
            return Icons.braces; // the one of its leaves
        case "migrationsFolder":
            return Icons.arrowRightLeft;
        case "pendingFolder":
            return Icons.clock;
        case "appliedFolder":
            return Icons.circleCheck;
        case "orphansFolder":
            return Icons.fileX;
        case "migration":
            return Icons.fileCode;
        case "user":
            return Icons.userRound;
        case "table":
            return Icons.table;
        case "view":
        case "materializedView":
            return Icons.eye;
        case "column":
            return Icons.columns3;
        case "index":
            return Icons.hash;
        case "foreignKey":
            return Icons.link;
        case "function":
        case "procedure":
            return Icons.squareFunction;
        default:
            return Icons.braces;
        }
    }

    // The icons are decorative: the kind is also said in words.
    function kindLabel(k) {
        switch (k) {
        case "database":
            return qsTr("Database");
        case "schema":
            return qsTr("Schema");
        case "table":
            return qsTr("Table");
        case "view":
            return qsTr("View");
        case "materializedView":
            return qsTr("Materialized view");
        case "column":
            return qsTr("Column");
        case "index":
            return qsTr("Index");
        case "foreignKey":
            return qsTr("Foreign key");
        case "function":
            return qsTr("Function");
        case "procedure":
            return qsTr("Procedure");
        case "sequence":
            return qsTr("Sequence");
        case "trigger":
            return qsTr("Trigger");
        case "user":
            return qsTr("User");
        case "migration":
            return qsTr("Migration");
        case "migrationsFolder":
            return qsTr("Migrations folder");
        case "pendingFolder":
            return qsTr("Pending migrations");
        case "appliedFolder":
            return qsTr("Applied migrations");
        case "orphansFolder":
            return qsTr("Migrations without a file");
        case "error":
            return qsTr("Error");
        default:
            return isFolder ? qsTr("Folder") : "";
        }
    }

    // A search leaves the nodes as the user had them: a folded one says what it hides.
    readonly property int foldedMatches: expandable && !expanded ? filterMatches : 0
    readonly property string matchesText: qsTr("%n match(es)", "", foldedMatches)

    function describe() {
        const parts = [];
        if (isConnection)
            parts.push(connected ? qsTr("Connected") : qsTr("Not connected"), summary, pendingText);
        else if (isFolder)
            parts.push(kindLabel(kind), detail !== "" ? qsTr("%n item(s)", "", Number(detail)) : "");
        else if (kind === "migration")
            parts.push(kindLabel(kind), stateText, qsTr("Press Enter to open"));
        else if (kind === "trigger")
            parts.push(kindLabel(kind), detail !== "" ? qsTr("on %1").arg(detail) : "");
        else
            parts.push(kindLabel(kind), detail);
        if (foldedMatches > 0)
            parts.push(matchesText);
        parts.push(qsTr("level %1").arg(depth + 1), qsTr("%1 of %2").arg(position).arg(setSize));
        if (isError)
            parts.push(qsTr("Press Enter to retry"));
        return parts.filter(s => s !== "").join(", ");
    }

    implicitHeight: Math.max(Theme.controlHeight, content.implicitHeight + Theme.spacing * 2)

    TableView.onReused: detailsOpen = false

    // The wrapped texts only know their height once the row has its width; TableView
    // keeps the height it measured first, so rows overlapped or left gaps. Re-measure.
    // Qt.callLater only coalesces calls with the same function, so it gets root's own
    // relayoutTree(): a burst of rows measuring themselves costs one forceLayout().
    onImplicitHeightChanged: Qt.callLater(list.relayoutTree)

    Accessible.role: Accessible.TreeItem
    Accessible.name: isConnection ? [name, providerName, colorName, production ? qsTr("production") : ""].filter(s => s !== "").join(", ") : name
    Accessible.description: describe()
    Accessible.expandable: expandable
    Accessible.expanded: expanded
    Accessible.selected: current
    Accessible.focusable: true
    Accessible.focused: current && node.treeView.activeFocus

    ConnectionTint {
        id: tint

        colorIndex: node.isConnection && node.hasColor ? node.colorIndex : -1
    }

    Rectangle {
        anchors.fill: parent
        radius: Theme.radius
        color: node.tinted ? tint.fill : node.current ? Theme.selectionBg : hover.hovered ? Theme.bgHover : Qt.alpha(Theme.bgSurface, 0)
        // On a color the selected row has a frame as well as the bar.
        border.width: node.tinted && node.current ? Theme.focusRingWidth : 0
        border.color: tint.ink

        // Hover on a colored row: a veil of the readable color.
        Rectangle {
            anchors.fill: parent
            radius: parent.radius
            visible: node.tinted && hover.hovered && !node.current
            color: Qt.alpha(tint.ink, 0.16)
        }

        // Where a dragged connection would land (the label by the pointer says it in words).
        Rectangle {
            anchors.fill: parent
            radius: parent.radius
            visible: node.kind === "connectionFolder" && list.dragId !== "" && list.dropFolder === node.folderId
            color: Qt.alpha(Theme.accent, 0)
            border.width: Theme.focusRingWidth
            border.color: Theme.accent
        }

        // The color of the connection the row belongs to (the bar of its row, as in DBeaver).
        Rectangle {
            id: connectionBar

            visible: node.barred
            width: Theme.focusRingWidth * 2
            height: parent.height
            color: node.barred ? Theme.connectionColor(node.connectionColor) : Qt.alpha(Theme.bgSurface, 0)
        }

        // The current row is marked by a bar as well as by its fill.
        Rectangle {
            visible: node.current
            x: node.barred ? connectionBar.width : 0
            width: node.tinted ? Theme.focusRingWidth * 2 : Theme.focusRingWidth
            height: parent.height
            color: node.tinted ? tint.ink : Theme.accent
        }
    }

    RowLayout {
        id: content

        anchors.fill: parent
        // The same margin above and below: implicitHeight counts Theme.spacing * 2 for it.
        anchors.topMargin: Theme.spacing
        anchors.bottomMargin: Theme.spacing
        anchors.leftMargin: Theme.spacing + node.depth * Theme.spacing * 4
        anchors.rightMargin: Theme.spacing * 2
        spacing: Theme.spacing

        // The expander. Decorative: the expanded state is on the item itself.
        Item {
            id: expander

            Layout.alignment: Qt.AlignTop
            Layout.preferredWidth: Theme.spacing * 6
            Layout.preferredHeight: Math.max(Theme.controlHeight - Theme.spacing * 2, Theme.spacing * 6)

            Icon {
                anchors.centerIn: parent
                visible: node.expandable
                text: node.expanded ? Icons.chevronDown : Icons.chevronRight
                color: node.mutedColor
            }
        }

        Icon {
            id: kindIcon

            Layout.alignment: Qt.AlignTop
            Layout.preferredHeight: expander.Layout.preferredHeight
            visible: node.kind !== "empty"
            // A connection shows its state, not its kind: a plug with a check when connected,
            // a cut plug when not (the words are in the row's name and the tooltip).
            text: node.isLoading ? Icons.loaderCircle : node.isError ? Icons.circleAlert : node.isConnection ? (node.connected ? Icons.plug : Icons.unplug) : node.iconFor(node.kind)
            color: node.isError && !node.current ? Theme.danger : node.mutedColor

            RotationAnimator on rotation {
                running: node.isLoading && kindIcon.visible && Theme.animationDuration > 0
                from: 0
                to: 360
                duration: 1000
                loops: Animation.Infinite
            }

            // The check of a connected connection, in the corner of the plug.
            Icon {
                objectName: "connectedCheck"
                visible: node.isConnection && node.connected
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                anchors.bottomMargin: Theme.spacing / 2
                font.pointSize: Theme.fontSize * 0.75
                font.bold: true
                text: Icons.check
                color: kindIcon.color
            }

            HoverHandler {
                id: stateHover

                enabled: node.isConnection
            }

            QToolTip {
                visible: node.isConnection && stateHover.hovered
                delay: 500
                text: node.connected ? qsTr("Connected") : qsTr("Not connected")
            }
        }

        ColumnLayout {
            Layout.fillWidth: true
            Layout.alignment: Qt.AlignTop
            spacing: 0

            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.spacing

                Text {
                    id: nameText

                    Layout.fillWidth: true
                    Layout.topMargin: Math.max(0, (expander.Layout.preferredHeight - implicitHeight) / 2)
                    text: node.displayName
                    font.pointSize: Theme.fontSize
                    font.bold: node.isConnection
                    font.italic: node.kind === "empty"
                    color: node.isError && !node.current ? Theme.danger : node.kind === "empty" || node.isLoading ? node.mutedColor : node.textColor
                    // A migration is one line, cut with "…" when it does not fit; its full name is the tooltip.
                    wrapMode: node.kind === "migration" ? Text.NoWrap : Text.WrapAtWordBoundaryOrAnywhere
                    elide: node.kind === "migration" ? Text.ElideRight : Text.ElideNone
                    Accessible.ignored: true // the item itself carries name and description

                    HoverHandler {
                        id: nameHover

                        enabled: node.kind === "migration"
                    }

                    QToolTip {
                        visible: node.kind === "migration" && nameHover.hovered
                        delay: 500
                        text: node.name + (node.batch >= 0 ? ", " + qsTr("batch %1").arg(node.batch) : "")
                    }
                }

                // The state of a migration, as an icon next to its name (the words are in the row's description).
                Icon {
                    Layout.alignment: Qt.AlignTop
                    Layout.topMargin: Math.max(0, (expander.Layout.preferredHeight - implicitHeight) / 2)
                    visible: node.kind === "migration"
                    text: node.stateIcon
                    color: node.mutedColor
                }

                // How many items a folder holds, once it is known.
                Text {
                    Layout.alignment: Qt.AlignTop
                    Layout.topMargin: Math.max(0, (expander.Layout.preferredHeight - implicitHeight) / 2)
                    visible: node.isFolder && node.detail !== ""
                    text: node.detail
                    font.pointSize: Theme.fontSize
                    color: node.mutedColor
                    Accessible.ignored: true // in the item's description
                }
            }

            Text {
                Layout.alignment: Qt.AlignTop
                visible: node.foldedMatches > 0
                text: node.matchesText
                font.pointSize: Theme.fontSize
                font.bold: true
                color: node.textColor
                Accessible.ignored: true // in the item's description
            }

            Text {
                Layout.fillWidth: true
                visible: text !== ""
                // A migration's batch is in its tooltip and description, not on the row.
                text: node.isConnection ? node.connectionDetail : node.isError || node.isFolder || node.kind === "migration" ? "" : node.detail
                font.pointSize: Theme.fontSize
                color: node.mutedColor
                wrapMode: Text.WrapAtWordBoundaryOrAnywhere
                Accessible.ignored: true
            }

            ProductionBadge {
                visible: node.isConnection && node.production === true
                framed: node.tinted
            }

            // Pending migrations of the linked project (H12): text, not only color.
            Text {
                visible: node.pendingText !== ""
                text: node.pendingText
                font.pointSize: Theme.fontSize
                font.bold: true
                color: node.textColor
                Accessible.ignored: true // already in the row's description
            }

            // Error row: Retry and the collapsible technical details. Enter retries and
            // Space opens the details from the keyboard; the buttons are for the pointer.
            RowLayout {
                visible: node.isError
                spacing: Theme.spacing

                QButton {
                    text: qsTr("Retry")
                    focusPolicy: Qt.NoFocus
                    onClicked: {
                        node.treeView.selectionModel.setCurrentIndex(node.treeView.index(node.row, 0), ItemSelectionModel.ClearAndSelect);
                        list.connections.tree.retry(node.treeView.index(node.row, 0));
                    }
                }

                QButton {
                    visible: node.detail !== ""
                    variant: "flat"
                    text: qsTr("Technical details")
                    iconGlyph: node.detailsOpen ? Icons.chevronDown : Icons.chevronRight
                    focusPolicy: Qt.NoFocus
                    onClicked: node.toggleDetails()

                    Accessible.expandable: true
                    Accessible.expanded: node.detailsOpen
                }
            }

            TextEdit {
                id: clipboard

                Layout.fillWidth: true
                visible: node.isError && node.detailsOpen && node.detail !== ""
                readOnly: true
                selectByMouse: true
                text: node.detail
                wrapMode: TextEdit.WrapAnywhere
                font.family: Theme.monoFontFamily
                font.pointSize: Theme.fontSize
                color: node.textColor
                selectionColor: Theme.selectionFg
                selectedTextColor: Theme.selectionBg

                Accessible.role: Accessible.StaticText
                Accessible.name: qsTr("Technical details")
                Accessible.description: text
            }
        }
    }

    HoverHandler {
        id: hover
    }

    TapHandler {
        onTapped: point => {
            node.treeView.selectionModel.setCurrentIndex(node.treeView.index(node.row, 0), ItemSelectionModel.ClearAndSelect);
            node.treeView.forceActiveFocus(Qt.MouseFocusReason);
            if (node.expandable && point.position.x < expander.x + expander.width + content.anchors.leftMargin)
                // qmllint disable missing-property
                list.tree.toggleRow(node.row);
                // qmllint enable missing-property
        }
        onDoubleTapped: point => {
            // The same as Enter: a table or view opens its data, a routine, sequence or trigger its
            // DDL, anything else expands or collapses.
            if (point.position.x >= expander.x + expander.width + content.anchors.leftMargin)
                // qmllint disable missing-property
                list.tree.activateRow(node.row);
                // qmllint enable missing-property
        }
    }

    TapHandler {
        acceptedButtons: Qt.RightButton
        onTapped: {
            const idx = node.treeView.index(node.row, 0);
            node.treeView.selectionModel.setCurrentIndex(idx, ItemSelectionModel.ClearAndSelect);
            node.treeView.forceActiveFocus(Qt.MouseFocusReason);
            list.popupMenu(node, idx);
        }
    }
}
