pragma ComponentBehavior: Bound
import QtQuick
import Quarry.Controls

// The context menu of a column of a data tab: sort, filter by the value of the current cell, copy and
// paste. Split from DataTab.qml; `tab` is the data tab it belongs to.
QMenu {
    id: columnMenu

    // The data tab this menu belongs to.
    required property Item tab

    property string columnName: ""
    property bool hasCell: false
    property bool cellIsNull: false
    property string cellValue: ""
    property bool hasClip: false
    property string clipValue: ""
    property bool hasColumnFilter: false
    // Why an item is unavailable, in the order the conditions are checked.
    readonly property string savingReason: qsTr("Unavailable while changes are being saved.")
    readonly property string cellReason: tab.saving ? savingReason : qsTr("Open this menu on a cell to filter by its value.")
    readonly property string clipReason: tab.saving ? savingReason : qsTr("The clipboard has no text.")

    title: columnName !== "" ? qsTr("Column %1").arg(columnName) : qsTr("Column options")

    QMenuItem {
        text: qsTr("Sort ascending (ASC)")
        iconGlyph: Icons.arrowUpNarrowWide
        enabled: !tab.saving && columnMenu.columnName !== ""
        disabledReason: columnMenu.savingReason
        onTriggered: {
            if (tab.queries && tab.tabId !== "")
                tab.queries.setColumnSort(tab.tabId, columnMenu.columnName, false);
        }
    }

    QMenuItem {
        text: qsTr("Sort descending (DESC)")
        iconGlyph: Icons.arrowDownWideNarrow
        enabled: !tab.saving && columnMenu.columnName !== ""
        disabledReason: columnMenu.savingReason
        onTriggered: {
            if (tab.queries && tab.tabId !== "")
                tab.queries.setColumnSort(tab.tabId, columnMenu.columnName, true);
        }
    }

    QMenuItem {
        text: qsTr("Add to filter")
        iconGlyph: Icons.listFilter
        enabled: !tab.saving && columnMenu.columnName !== ""
        disabledReason: columnMenu.savingReason
        onTriggered: tab.filterAssist.addCondition(columnMenu.columnName)
    }

    QMenuSeparator {}

    QMenuHeading {
        text: qsTr("Cell value")
    }

    QMenuItem {
        text: columnMenu.cellIsNull ? qsTr("= NULL") : columnMenu.hasCell ? qsTr("= '%1'").arg(tab.previewValue(columnMenu.cellValue)) : qsTr("= (no cell)")
        iconGlyph: Icons.equal
        enabled: !tab.saving && columnMenu.hasCell
        disabledReason: columnMenu.cellReason
        onTriggered: {
            if (tab.queries && tab.tabId !== "")
                tab.queries.addColumnFilter(tab.tabId, columnMenu.columnName, columnMenu.cellIsNull ? "isNull" : "equals", columnMenu.cellIsNull ? "" : columnMenu.cellValue);
        }
    }

    QMenuItem {
        text: columnMenu.cellIsNull ? qsTr("<> NULL") : columnMenu.hasCell ? qsTr("<> '%1'").arg(tab.previewValue(columnMenu.cellValue)) : qsTr("<> (no cell)")
        iconGlyph: Icons.equalNot
        enabled: !tab.saving && columnMenu.hasCell
        disabledReason: columnMenu.cellReason
        onTriggered: {
            if (tab.queries && tab.tabId !== "")
                tab.queries.addColumnFilter(tab.tabId, columnMenu.columnName, columnMenu.cellIsNull ? "isNotNull" : "notEquals", columnMenu.cellIsNull ? "" : columnMenu.cellValue);
        }
    }

    QMenuItem {
        text: !columnMenu.cellIsNull && columnMenu.hasCell ? qsTr("LIKE '%%1%'").arg(tab.previewValue(columnMenu.cellValue)) : qsTr("LIKE '%…%'")
        iconGlyph: Icons.search
        enabled: !tab.saving && columnMenu.hasCell && !columnMenu.cellIsNull
        disabledReason: columnMenu.hasCell && !tab.saving ? qsTr("NULL has no text to match.") : columnMenu.cellReason
        onTriggered: {
            if (tab.queries && tab.tabId !== "")
                tab.queries.addColumnFilter(tab.tabId, columnMenu.columnName, "contains", columnMenu.cellValue);
        }
    }

    QMenuSeparator {}

    QMenuHeading {
        text: qsTr("Clipboard")
    }

    QMenuItem {
        text: columnMenu.hasClip ? qsTr("= '%1'").arg(tab.previewValue(columnMenu.clipValue)) : qsTr("= (empty)")
        iconGlyph: Icons.equal
        enabled: !tab.saving && columnMenu.hasClip
        disabledReason: columnMenu.clipReason
        onTriggered: {
            if (tab.queries && tab.tabId !== "")
                tab.queries.addColumnFilter(tab.tabId, columnMenu.columnName, "equals", columnMenu.clipValue);
        }
    }

    QMenuItem {
        text: columnMenu.hasClip ? qsTr("<> '%1'").arg(tab.previewValue(columnMenu.clipValue)) : qsTr("<> (empty)")
        iconGlyph: Icons.equalNot
        enabled: !tab.saving && columnMenu.hasClip
        disabledReason: columnMenu.clipReason
        onTriggered: {
            if (tab.queries && tab.tabId !== "")
                tab.queries.addColumnFilter(tab.tabId, columnMenu.columnName, "notEquals", columnMenu.clipValue);
        }
    }

    QMenuItem {
        text: columnMenu.hasClip ? qsTr("LIKE '%%1%'").arg(tab.previewValue(columnMenu.clipValue)) : qsTr("LIKE '%…%'")
        iconGlyph: Icons.search
        enabled: !tab.saving && columnMenu.hasClip
        disabledReason: columnMenu.clipReason
        onTriggered: {
            if (tab.queries && tab.tabId !== "")
                tab.queries.addColumnFilter(tab.tabId, columnMenu.columnName, "contains", columnMenu.clipValue);
        }
    }

    QMenuSeparator {}

    QMenuItem {
        text: qsTr("Clear column")
        iconGlyph: Icons.filterX
        enabled: !tab.saving && columnMenu.hasColumnFilter
        disabledReason: tab.saving ? columnMenu.savingReason : qsTr("This column has no filter.")
        onTriggered: {
            if (tab.queries && tab.tabId !== "")
                tab.queries.clearColumnFilters(tab.tabId, columnMenu.columnName);
        }
    }
}
