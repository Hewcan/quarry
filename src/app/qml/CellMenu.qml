pragma ComponentBehavior: Bound
import QtQuick
import Quarry.Controls

// The context menu of a cell of the results grid: copy, paste, filter, order, navigate and edit.
// What only a table opened from the tree can do stays in the menu, disabled with the reason.
QMenu {
    id: menu

    required property var grid // QuarryGrid

    // The cell and the selection the menu was opened on.
    property int row: 0
    property int column: 0
    property string columnName: ""
    property var selected: ({})
    property var tab: null // DataTab, null for a query result
    property var edits: null
    property string editReason: ""
    property string nullReason: ""
    property string defaultReason: ""
    property bool cellIsNull: false
    property string cellValue: ""
    property bool hasColumnFilter: false

    readonly property bool canView: tab !== null && tab.queries !== null && tab.tabId !== "" && !tab.saving
    readonly property string viewReason: tab === null ? qsTr("Only in a table opened from the tree.") : qsTr("Unavailable while changes are being saved.")
    readonly property string readOnlyReason: qsTr("Only in a table opened from the tree.")

    function openFor(item) {
        row = grid.currentRow;
        column = grid.currentColumn;
        columnName = grid.results.columnName(column);
        selected = grid.selection;
        tab = grid.dataTab;
        edits = grid.edits;
        editReason = edits ? edits.blockReason(row, column) : readOnlyReason;
        nullReason = edits ? edits.nullBlockReason(row, column) : readOnlyReason;
        defaultReason = edits ? edits.defaultBlockReason(row, column) : readOnlyReason;
        cellIsNull = edits ? edits.isNullAt(row, column) : false;
        cellValue = edits ? edits.editText(row, column) : "";
        hasColumnFilter = canView && tab.queries.hasColumnFilter(tab.tabId, columnName);
        if (item)
            popup(item, 0, item.height);
        else
            popup();
    }

    function copyAs(format, header) {
        grid.copyAs(format, selected.top, selected.left, selected.bottom, selected.right, header);
    }

    function filter(op, value) {
        tab.queries.addColumnFilter(tab.tabId, columnName, op, value);
    }

    title: qsTr("Cell options")

    QMenuItem {
        text: qsTr("Copy")
        iconGlyph: Icons.copy
        onTriggered: menu.grid.copySelection(false)
    }

    QMenu {
        title: qsTr("Advanced copy")

        QMenuItem {
            text: qsTr("With headers")
            onTriggered: menu.grid.copySelection(true)
        }
        QMenuItem {
            text: qsTr("CSV")
            onTriggered: menu.copyAs("csv", true)
        }
        QMenuItem {
            text: qsTr("Markdown")
            onTriggered: menu.copyAs("markdown", true)
        }
        QMenuItem {
            text: qsTr("JSON")
            onTriggered: menu.copyAs("json", true)
        }
        QMenuItem {
            text: qsTr("SQL INSERT")
            onTriggered: menu.copyAs("insert", true)
        }
        QMenuItem {
            text: qsTr("SQL IN list")
            enabled: menu.selected.left === menu.selected.right
            disabledReason: qsTr("Select cells of one column.")
            onTriggered: menu.copyAs("in", false)
        }
        QMenuItem {
            text: qsTr("Column name")
            enabled: menu.grid.queries !== null
            onTriggered: menu.grid.queries.copyTextToClipboard(menu.columnName)
        }
    }

    QMenuItem {
        text: qsTr("Paste")
        enabled: menu.editReason === ""
        disabledReason: menu.editReason
        onTriggered: menu.grid.paste(false)
    }

    QMenu {
        title: qsTr("Advanced paste")

        QMenuItem {
            text: qsTr("Empty values as NULL")
            enabled: menu.editReason === ""
            disabledReason: menu.editReason
            onTriggered: menu.grid.paste(true)
        }
        QMenuItem {
            text: qsTr("Fill the selection with the clipboard")
            enabled: menu.editReason === ""
            disabledReason: menu.editReason
            onTriggered: menu.grid.fillSelection()
        }
    }

    QMenuSeparator {}

    QMenu {
        title: qsTr("Filter")

        QMenuItem {
            text: menu.cellIsNull ? qsTr("= NULL") : qsTr("= this value")
            enabled: menu.canView
            disabledReason: menu.viewReason
            onTriggered: menu.filter(menu.cellIsNull ? "isNull" : "equals", menu.cellIsNull ? "" : menu.cellValue)
        }
        QMenuItem {
            text: menu.cellIsNull ? qsTr("<> NULL") : qsTr("<> this value")
            enabled: menu.canView
            disabledReason: menu.viewReason
            onTriggered: menu.filter(menu.cellIsNull ? "isNotNull" : "notEquals", menu.cellIsNull ? "" : menu.cellValue)
        }
        QMenuItem {
            text: qsTr("Contains this value")
            enabled: menu.canView && !menu.cellIsNull
            disabledReason: menu.canView ? qsTr("NULL has no text to match.") : menu.viewReason
            onTriggered: menu.filter("contains", menu.cellValue)
        }
        QMenuItem {
            text: qsTr("Clear column")
            iconGlyph: Icons.filterX
            enabled: menu.canView && menu.hasColumnFilter
            disabledReason: menu.canView ? qsTr("This column has no filter.") : menu.viewReason
            onTriggered: menu.tab.queries.clearColumnFilters(menu.tab.tabId, menu.columnName)
        }
    }

    QMenu {
        title: qsTr("Order")

        QMenuItem {
            text: qsTr("Sort ascending (ASC)")
            iconGlyph: Icons.arrowUpNarrowWide
            enabled: menu.canView
            disabledReason: menu.viewReason
            onTriggered: menu.tab.queries.setColumnSort(menu.tab.tabId, menu.columnName, false)
        }
        QMenuItem {
            text: qsTr("Sort descending (DESC)")
            iconGlyph: Icons.arrowDownWideNarrow
            enabled: menu.canView
            disabledReason: menu.viewReason
            onTriggered: menu.tab.queries.setColumnSort(menu.tab.tabId, menu.columnName, true)
        }
    }

    QMenu {
        title: qsTr("Navigate")

        QMenuItem {
            text: qsTr("Go to related row")
            iconGlyph: Icons.arrowRight
            enabled: menu.tab !== null && menu.tab.canGoToRelated
            disabledReason: menu.tab === null ? menu.readOnlyReason : qsTr("The current column is not a foreign key.")
            onTriggered: menu.tab.goToRelated()
        }
        QMenuItem {
            text: qsTr("Back")
            enabled: menu.tab !== null && menu.tab.canGoBack
            disabledReason: menu.tab === null ? menu.readOnlyReason : qsTr("There is no previous view.")
            onTriggered: menu.tab.goBack()
        }
        QMenuItem {
            text: qsTr("Forward")
            enabled: menu.tab !== null && menu.tab.canGoForward
            disabledReason: menu.tab === null ? menu.readOnlyReason : qsTr("There is no next view.")
            onTriggered: menu.tab.goForward()
        }
    }

    QMenu {
        title: qsTr("Edit")

        QMenuItem {
            text: qsTr("Edit cell")
            iconGlyph: Icons.pencil
            enabled: menu.editReason === ""
            disabledReason: menu.editReason
            // After the menu has given the focus back, or closing it would end the edit.
            onTriggered: Qt.callLater(menu.grid.startEdit)
        }
        QMenuItem {
            text: qsTr("Set to NULL")
            enabled: menu.nullReason === ""
            disabledReason: menu.nullReason
            onTriggered: menu.grid.setNull()
        }
        QMenuItem {
            text: qsTr("Set to DEFAULT")
            enabled: menu.defaultReason === ""
            disabledReason: menu.defaultReason
            onTriggered: menu.grid.setDefault()
        }
        QMenuItem {
            text: qsTr("Duplicate row")
            enabled: menu.edits !== null && menu.edits.editable
            disabledReason: menu.editReason
            onTriggered: menu.grid.duplicateRow()
        }
        QMenuItem {
            text: qsTr("Delete rows")
            iconGlyph: Icons.trash2
            enabled: menu.edits !== null && menu.edits.editable
            disabledReason: menu.editReason
            onTriggered: menu.grid.deleteSelected()
        }
    }
}
