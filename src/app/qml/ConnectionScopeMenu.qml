pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Templates as T
import Quarry.Controls

// The search options menu of the connection list: what the filter looks at. Split from
// ConnectionList.qml; `list` is the list it belongs to.
QMenu {
    id: scopeMenu

    // The ConnectionList this menu belongs to.
    required property Item list

    title: qsTr("Search options")
    onAboutToShow: list.refreshMigrations()

    ConnectionScopeItem {
        list: scopeMenu.list
        scope: SchemaTreeModel.Everything
    }

    ConnectionScopeItem {
        list: scopeMenu.list
        scope: SchemaTreeModel.Connections
    }

    ConnectionScopeItem {
        list: scopeMenu.list
        scope: SchemaTreeModel.Databases
    }

    ConnectionScopeItem {
        list: scopeMenu.list
        scope: SchemaTreeModel.Tables
    }

    ConnectionScopeItem {
        list: scopeMenu.list
        scope: SchemaTreeModel.Views
    }

    ConnectionScopeItem {
        list: scopeMenu.list
        scope: SchemaTreeModel.Users
    }

    // Off, with the reason in words (also its description), while no connection has a project.
    ConnectionScopeItem {
        list: scopeMenu.list
        scope: SchemaTreeModel.Migrations
        enabled: list.migrationsAvailable
        Accessible.description: enabled ? "" : qsTr("No connection has migrations configured")
    }

    QMenuItem {
        visible: !list.migrationsAvailable
        height: visible ? implicitHeight : 0
        enabled: false
        // Empty while it is not needed, so it does not widen the menu.
        text: list.migrationsAvailable ? "" : qsTr("No connection has migrations configured")
    }
}
