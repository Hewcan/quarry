pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import Quarry.Controls

// The editing toolbar of a data tab: refresh, apply, discard, row editing, export, the record panel,
// the structure tab and the rows group. Split from DataTab.qml; `tab` is the data tab it belongs to.
Flow {
    id: toolbar

    // The data tab this toolbar belongs to.
    required property Item tab

    readonly property alias applyBtn: applyBtn
    readonly property alias countBtn: countBtn
    readonly property alias countText: countText
    readonly property alias deleteBtn: deleteBtn
    readonly property alias discardBtn: discardBtn
    readonly property alias duplicateBtn: duplicateBtn
    readonly property alias exportBtn: exportBtn
    readonly property alias insertBtn: insertBtn
    readonly property alias recordBtn: recordBtn
    readonly property alias refreshBtn: refreshBtn
    readonly property alias rowsField: rowsField
    readonly property alias structureBtn: structureBtn

    Layout.fillWidth: true
    Layout.margins: Theme.spacing
    spacing: Theme.spacing

    Accessible.role: Accessible.ToolBar
    Accessible.name: qsTr("Table editing toolbar")

    IconButton {
        id: refreshBtn

        accessibleName: qsTr("Refresh")
        shortcutText: tab.shortcutOf("data.refresh")
        iconGlyph: Icons.refreshCw
        enabled: !(tab.queryState?.running ?? false) && !tab.saving
        onClicked: tab.run("data.refresh")
    }

    IconButton {
        id: applyBtn

        accessibleName: qsTr("Save changes")
        shortcutText: tab.shortcutOf("data.apply")
        iconGlyph: Icons.save
        variant: "primary"
        enabled: (tab.edits?.pendingCount ?? 0) > 0 && !tab.saving && !tab.reloading
        Accessible.description: tab.reloading ? tab.reloadReason : shortcutText
        onClicked: tab.run("data.apply")
    }

    IconButton {
        id: discardBtn

        accessibleName: qsTr("Cancel changes")
        shortcutText: tab.shortcutOf("data.discard")
        iconGlyph: Icons.x
        enabled: (tab.edits?.pendingCount ?? 0) > 0 && !tab.saving && !tab.reloading
        Accessible.description: tab.reloading ? tab.reloadReason : shortcutText
        onClicked: tab.run("data.discard")
    }

    IconButton {
        id: insertBtn

        accessibleName: qsTr("Insert row")
        shortcutText: tab.shortcutOf("data.insertRow")
        iconGlyph: Icons.plus
        enabled: (tab.edits?.editable ?? false) && !tab.saving && !tab.reloading
        Accessible.description: tab.reloading ? tab.reloadReason : shortcutText
        onClicked: tab.run("data.insertRow")
    }

    IconButton {
        id: duplicateBtn

        accessibleName: qsTr("Duplicate row")
        shortcutText: tab.shortcutOf("data.duplicateRow")
        iconGlyph: Icons.copy
        enabled: (tab.edits?.editable ?? false) && !tab.saving && !tab.reloading && tab.grid.rowCount > 0
        Accessible.description: tab.reloading ? tab.reloadReason : shortcutText
        onClicked: tab.run("data.duplicateRow")
    }

    IconButton {
        id: deleteBtn

        accessibleName: qsTr("Delete rows")
        shortcutText: tab.shortcutOf("data.deleteRows")
        iconGlyph: Icons.trash2
        enabled: (tab.edits?.editable ?? false) && !tab.saving && !tab.reloading
        Accessible.description: tab.reloading ? tab.reloadReason : shortcutText
        onClicked: tab.run("data.deleteRows")
    }

    // The hover goes to the holder: a disabled button gets none, and the reason shows there.
    Item {
        width: exportBtn.width
        height: exportBtn.height

        IconButton {
            id: exportBtn

            accessibleName: qsTr("Export…")
            shortcutText: enabled ? tab.shortcutOf("export.open") : ""
            iconGlyph: Icons.download
            enabled: (tab.exporter?.info.available ?? false) && !(tab.exporter?.busy ?? false) && !tab.saving
            // A disabled button cannot take the focus, so the reason is also its description.
            Accessible.description: enabled ? shortcutText : (tab.exporter?.info.reason ?? "")
            onClicked: tab.run("export.open")
        }

        QToolTip {
            visible: !exportBtn.enabled && exportHover.hovered && text !== ""
            delay: 500
            text: tab.exporter?.info.reason ?? ""
        }

        HoverHandler {
            id: exportHover
        }
    }

    IconButton {
        id: recordBtn

        accessibleName: qsTr("Record view")
        shortcutText: tab.shortcutOf("data.toggleRecord")
        iconGlyph: Icons.panelRight
        // The button's own checkable too: Qt reports that one to screen readers.
        checkable: true
        Accessible.checkable: true
        Accessible.checked: tab.recordOpen

        Binding {
            target: recordBtn
            property: "checked"
            value: tab.recordOpen
        }
        Accessible.description: qsTr("Shows the fields of the current row beside the table. %1").arg(shortcutText)
        onClicked: tab.run("data.toggleRecord")
    }

    IconButton {
        id: structureBtn

        accessibleName: qsTr("Structure")
        shortcutText: tab.shortcutOf("table.showStructure")
        iconGlyph: Icons.tableProperties
        Accessible.description: qsTr("Shows the columns, indexes, foreign keys and DDL of this table. %1").arg(shortcutText)
        onClicked: tab.run("table.showStructure")
    }

    Row {
        height: insertBtn.height
        spacing: Theme.spacing

        Icon {
            anchors.verticalCenter: parent.verticalCenter
            visible: tab.saving || (tab.edits?.pendingCount ?? 0) > 0
            text: tab.saving ? Icons.loaderCircle : Icons.pencil
        }

        Text {
            id: pending

            anchors.verticalCenter: parent.verticalCenter
            text: tab.saving ? qsTr("Saving…") : (tab.edits?.pendingText ?? "")
            font.pointSize: Theme.fontSize
            font.bold: true
            color: Theme.fgDefault

            Accessible.role: Accessible.StaticText
            Accessible.name: text
        }
    }

    // The rows: how many are loaded when a table opens (a setting), the count button and
    // what is loaded now ("200+" until the end is known, the exact total once counted).
    // One Row, so the three stay together when the toolbar wraps.
    Row {
        id: rowsGroup

        height: insertBtn.height
        spacing: Theme.spacing

        QTextField {
            id: rowsField

            anchors.verticalCenter: parent.verticalCenter
            width: digits.advanceWidth + leftPadding + rightPadding
            horizontalAlignment: TextInput.AlignRight
            inputMethodHints: Qt.ImhDigitsOnly
            validator: RegularExpressionValidator {
                regularExpression: /[0-9]{0,5}/
            }
            accessibleName: qsTr("Rows to load")
            Accessible.description: tipText
            enabled: tab.queries !== null && !tab.saving
            onEditingFinished: tab.commitRows()

            readonly property string tipText: qsTr("Number of rows to load when a table is opened")

            // Room for the widest value (10 000).
            TextMetrics {
                id: digits

                font: rowsField.font
                text: "00000"
            }

            HoverHandler {
                id: rowsHover
            }

            QToolTip {
                visible: (rowsHover.hovered || rowsField.activeFocus) && rowsField.enabled
                delay: 500
                text: rowsField.tipText
            }
        }

        IconButton {
            id: countBtn

            anchors.verticalCenter: parent.verticalCenter
            accessibleName: tab.counting ? qsTr("Stop counting") : qsTr("Count rows")
            iconGlyph: tab.counting ? Icons.square : Icons.unfoldVertical
            enabled: tab.queries !== null && tab.tabId !== "" && !tab.saving && (tab.counting || (tab.loadedColumns > 0 && !(tab.queryState?.running ?? false)))
            Accessible.description: tab.counting ? qsTr("Stop counting the rows of the table") : qsTr("Count the rows of the table")
            onClicked: tab.toggleCount()

            Binding {
                target: countBtn.tooltip
                property: "text"
                value: tab.counting ? qsTr("Stop counting the rows of the table") : qsTr("Count the rows of the table")
            }
        }

        Text {
            id: countText

            anchors.verticalCenter: parent.verticalCenter
            // While the first page is still arriving nothing is known yet.
            visible: tab.counting || (tab.loadedColumns > 0 && (!(tab.queryState?.running ?? false) || tab.totalUnknown))
            text: tab.countSummary
            font.pointSize: Theme.fontSize
            font.bold: true
            color: Theme.fgDefault

            Accessible.role: Accessible.StaticText
            Accessible.name: tab.countDescription
        }
    }
}
