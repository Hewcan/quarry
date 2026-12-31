pragma ComponentBehavior: Bound
import QtQuick
import Quarry.Controls

// The folders of connections: their context menu and the dialogs that create, rename and delete one
// or move a connection. `list` is the ConnectionList it belongs to, which creates it on first use.
Item {
    id: root

    required property Item list
    readonly property var connections: list.connections

    readonly property alias menu: folderMenu
    readonly property alias nameDialog: nameDlg
    readonly property alias confirmDialog: confirmDlg
    readonly property alias moveDialog: moveDlg

    function folderName(id) {
        return connections.model.folders.find(f => f.id === id)?.name ?? "";
    }

    function askNew() {
        nameDlg.targetId = "";
        nameDlg.openFor(qsTr("New folder"), "", qsTr("Create"), "");
    }

    function askRename(id) {
        nameDlg.targetId = id;
        nameDlg.openFor(qsTr("Rename folder"), folderName(id), qsTr("Rename"), "");
    }

    function askDelete(id) {
        confirmDlg.targetId = id;
        confirmDlg.message = qsTr("Delete the folder “%1”? Its connections are not deleted: they move to the top level.").arg(folderName(id));
        confirmDlg.open();
    }

    function askMove(connectionId) {
        const connection = connections.model.get(connections.model.indexOf(connectionId));
        moveDlg.targetId = connectionId;
        moveDlg.openFor(connection.name, connections.model.folders, connection.folderId);
    }

    function popup(item, folderId, y) {
        folderMenu.targetId = folderId;
        folderMenu.popup(item, Theme.spacing * 2, y);
    }

    NameDialog {
        id: nameDlg

        property string targetId: "" // "" = a new folder

        fieldLabel: qsTr("Name of the folder")
        nameError: name => root.connections.folderNameError(name, targetId)
        onNamed: name => root.connections.saveFolder(targetId, name)
    }

    ConfirmActionDialog {
        id: confirmDlg

        property string targetId: ""

        title: qsTr("Delete folder")
        confirmText: qsTr("Delete folder")
        onConfirmed: root.connections.removeFolder(targetId)
    }

    MoveToDialog {
        id: moveDlg

        property string targetId: ""

        onChosen: folderId => root.connections.moveToFolder(targetId, folderId)
    }

    // The action runs once the menu has closed, so the dialog it opens remembers the tree as the
    // place to return the focus to.
    QMenu {
        id: folderMenu

        property string targetId: ""
        property string action: ""

        title: qsTr("Folder actions")
        onClosed: {
            const what = action;
            const id = targetId;
            action = "";
            if (what !== "")
                Qt.callLater(() => {
                    if (what === "toggle")
                        root.list.toggleCurrent();
                    else if (what === "new")
                        root.askNew();
                    else if (what === "rename")
                        root.askRename(id);
                    else
                        root.askDelete(id);
                });
        }

        QMenuItem {
            text: qsTr("Expand or collapse")
            shortcutText: CommandRegistry.displayShortcut("Enter")
            onTriggered: folderMenu.action = "toggle"
        }

        QMenuItem {
            text: qsTr("New folder…")
            onTriggered: folderMenu.action = "new"
        }

        QMenuItem {
            text: qsTr("Rename folder…")
            shortcutText: CommandRegistry.displayShortcut("F2")
            onTriggered: folderMenu.action = "rename"
        }

        QMenuItem {
            text: qsTr("Delete folder…")
            shortcutText: CommandRegistry.displayShortcut("Delete")
            onTriggered: folderMenu.action = "delete"
        }
    }
}
