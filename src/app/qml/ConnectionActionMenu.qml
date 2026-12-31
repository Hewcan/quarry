pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Templates as T
import Quarry.Controls

// The context menu of a node of the connection tree: connect, edit, open, dump and more. Split
// from ConnectionList.qml; `list` is the list it belongs to.
QMenu {
    id: actionMenu

    // The ConnectionList this menu belongs to.
    required property Item list

    // The chosen action runs once the menu has closed, so the dialog it opens remembers the
    // tree (not the menu) as the place to return the focus to. The actions are about the
    // connection the node belongs to.
    property string targetId: ""
    property bool isConnection: false
    property string action: ""
    property string database: ""
    property bool dumpAvailable: false
    property bool sessionsAvailable: false
    // What SchemaTreeModel.objectOf() says of the node the menu opened on.
    property var object: ({
            "openable": false
        })
    // Where the migration settings of the node the menu opened on live ({valid: false}: nowhere).
    property var migrationScope: ({
            "valid": false
        })

    // Where a new table would go (SchemaTreeModel.tableScopeOf() of the node).
    property var tableScope: ({
            "valid": false
        })

    title: qsTr("Connection actions")
    onClosed: {
        const id = targetId;
        const what = action;
        const scope = migrationScope;
        const db = database;
        const target = object;
        const newScope = tableScope;
        action = "";
        if (what !== "")
            Qt.callLater(() => {
                if (what === "edit")
                    list.editRequested(id);
                else if (what === "duplicate")
                    list.duplicateRequested(id);
                else if (what === "reconnect")
                    list.reconnectRequested(id);
                else if (what === "disconnect")
                    list.connections.tree.disconnectConnection(id);
                else if (what === "migrations")
                    list.migrationSettingsRequested(scope);
                else if (what === "structure")
                    list.showStructureRequested(target);
                else if (what === "editTable")
                    list.editTableRequested(target);
                else if (what === "newTable")
                    list.newTableRequested(newScope);
                else if (what === "dump")
                    list.dumpRequested(id, db);
                else if (what === "restore")
                    list.restoreRequested(id, db);
                else if (what === "sessions")
                    list.sessionsRequested(id);
                else if (what === "move")
                    list.folderTools().askMove(id);
                else
                    list.deleteRequested(id);
            });
    }

    QMenuItem {
        text: qsTr("Edit")
        onTriggered: actionMenu.action = "edit"
    }

    QMenuItem {
        text: qsTr("Duplicate")
        onTriggered: actionMenu.action = "duplicate"
    }

    QMenuItem {
        text: qsTr("Reconnect")
        iconGlyph: Icons.refreshCw
        onTriggered: actionMenu.action = "reconnect"
    }

    QMenuItem {
        text: qsTr("Disconnect")
        enabled: list.connections.tree.connectedIds.includes(actionMenu.targetId)
        disabledReason: qsTr("Not connected")
        onTriggered: actionMenu.action = "disconnect"
    }

    // The project whose migrations this database holds (type, folder, table...).
    QMenuItem {
        text: qsTr("Migrations…")
        visible: actionMenu.migrationScope.valid === true
        height: visible ? implicitHeight : 0
        onTriggered: actionMenu.action = "migrations"
    }

    // A table, view or materialized view: its columns, indexes, foreign keys and DDL. A sequence,
    // function, procedure or trigger: its DDL.
    QMenuItem {
        text: actionMenu.object.hasDdl === true ? qsTr("Show DDL") : qsTr("Show structure")
        shortcutText: CommandRegistry.displayShortcut("Ctrl+Shift+U")
        visible: actionMenu.object.openable === true || actionMenu.object.hasDdl === true
        height: visible ? implicitHeight : 0
        onTriggered: actionMenu.action = "structure"
    }

    // The table editor (H31), in the engines that have one.
    QMenuItem {
        text: qsTr("Edit table…")
        visible: actionMenu.object.kind === "table" && actionMenu.tableScope.valid === true
        height: visible ? implicitHeight : 0
        onTriggered: actionMenu.action = "editTable"
    }

    QMenuItem {
        text: qsTr("New table…")
        visible: actionMenu.tableScope.valid === true
        height: visible ? implicitHeight : 0
        onTriggered: actionMenu.action = "newTable"
    }

    // The database tools (H14, H32). Flat entries: this menu has no submenus anywhere else.
    QMenuSeparator {
        visible: actionMenu.dumpAvailable || actionMenu.sessionsAvailable
        height: visible ? implicitHeight : 0
    }

    QMenuItem {
        text: qsTr("Dump…")
        visible: actionMenu.dumpAvailable
        height: visible ? implicitHeight : 0
        onTriggered: actionMenu.action = "dump"
    }

    QMenuItem {
        text: qsTr("Restore…")
        visible: actionMenu.dumpAvailable
        height: visible ? implicitHeight : 0
        onTriggered: actionMenu.action = "restore"
    }

    QMenuItem {
        text: qsTr("Server sessions…")
        visible: actionMenu.sessionsAvailable
        height: visible ? implicitHeight : 0
        onTriggered: actionMenu.action = "sessions"
    }

    QMenuSeparator {}

    // The keyboard's way to do what dragging the connection does.
    QMenuItem {
        text: qsTr("Move to folder…")
        visible: actionMenu.isConnection
        height: visible ? implicitHeight : 0
        enabled: list.connections.model.folders.length > 0
        disabledReason: qsTr("There are no folders yet")
        onTriggered: actionMenu.action = "move"
    }

    QMenuItem {
        text: qsTr("Delete")
        shortcutText: actionMenu.isConnection ? CommandRegistry.displayShortcut("Delete") : ""
        onTriggered: actionMenu.action = "delete"
    }
}
