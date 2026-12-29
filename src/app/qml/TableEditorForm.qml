pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Quarry.Controls

// The form of the table editor (H31): the name, the columns, the indexes and the foreign keys of a
// table. What the engine cannot change in a table that exists is disabled, and `limits` says so in
// text above the form.
Flickable {
    id: root

    required property var editor // TableEditorController

    readonly property alias nameField: nameInput
    readonly property alias columnRows: columnRepeater
    readonly property alias indexRows: indexRepeater
    readonly property alias foreignKeyRows: keyRepeater
    readonly property alias addColumnButton: addColumn
    readonly property alias addIndexButton: addIndex
    readonly property alias addForeignKeyButton: addKey
    readonly property alias limitsText: limitsLabel
    readonly property bool changing: !editor.creating
    readonly property string limits: {
        if (!changing)
            return "";
        const out = [];
        if (!editor.alterColumns)
            out.push(qsTr("This engine cannot change the type, NOT NULL or the default value of a column that already exists."));
        if (!editor.alterConstraints)
            out.push(qsTr("It cannot add or remove primary keys, foreign keys or UNIQUE constraints either: create a new table and copy the rows to it."));
        if (editor.alterColumns)
            out.push(qsTr("The rows are converted to the new type by the engine. When it does not know how, write ALTER TABLE … USING in a query."));
        return out.join(" ");
    }

    signal said(string text)

    function focusRow(repeater, row) {
        // The row is laid out on the next pass.
        Qt.callLater(() => repeater.itemAt(row)?.firstField.forceActiveFocus(Qt.TabFocusReason));
    }

    // Takes a row out; the focus goes to the button that adds one, which never goes away.
    function removeRow(model, row, text, button) {
        button.forceActiveFocus(Qt.TabFocusReason);
        model.remove(row);
        said(text);
    }

    // The form is longer than the dialog: what takes the focus is scrolled into view.
    function reveal(item) {
        let p = item;
        while (p && p !== contentItem)
            p = p.parent;
        if (!p || !visible)
            return;
        const top = item.mapToItem(contentItem, 0, 0).y;
        const bottom = top + item.height;
        if (top < contentY)
            contentY = Math.max(0, top - Theme.spacing);
        else if (bottom > contentY + height)
            contentY = Math.min(contentHeight - height, bottom - height + Theme.spacing);
    }

    clip: true
    contentWidth: width
    contentHeight: page.implicitHeight
    boundsBehavior: Flickable.StopAtBounds

    T.ScrollBar.vertical: QScrollBar {
        id: pageBar
    }

    Connections {
        target: root.Window.window

        function onActiveFocusItemChanged() {
            root.reveal(root.Window.window.activeFocusItem);
        }
    }

    component Label: Text {
        Layout.fillWidth: true
        font.pointSize: Theme.fontSize
        color: Theme.fgMuted
        wrapMode: Text.WordWrap
    }

    // A field of a row: the fields share the width by `share`, whatever is written in them.
    component Field: QTextField {
        property int share: 1

        Layout.fillWidth: true
        Layout.preferredWidth: 0
        Layout.horizontalStretchFactor: share
        Layout.alignment: Qt.AlignTop
    }

    ColumnLayout {
        id: page

        width: root.width - pageBar.width - Theme.spacing * 2
        spacing: Theme.spacing * 2

        Label {
            text: qsTr("Table name")
            color: Theme.fgDefault
            Accessible.ignored: true
        }

        QTextField {
            id: nameInput

            Layout.fillWidth: true
            accessibleName: qsTr("Table name")
            text: root.editor.tableName
            onTextEdited: root.editor.tableName = text
        }

        RowLayout {
            Layout.fillWidth: true
            visible: root.limits !== ""
            spacing: Theme.spacing

            Icon {
                Layout.alignment: Qt.AlignTop
                text: Icons.info
                color: Theme.fgMuted
            }

            Text {
                id: limitsLabel

                Layout.fillWidth: true
                text: root.limits
                font.pointSize: Theme.fontSize
                color: Theme.fgDefault
                wrapMode: Text.WordWrap

                Accessible.role: Accessible.StaticText
                Accessible.name: text
            }
        }

        // ---- columns ----
        Heading {
            Layout.fillWidth: true
            level: 3
            text: qsTr("Columns")
        }

        Label {
            text: qsTr("Name, type and default value, as the engine writes them. Common types: %1.").arg(root.editor.commonTypes)
        }

        Repeater {
            id: columnRepeater

            model: root.editor.columns

            delegate: RowLayout {
                id: column

                required property int index
                required property var entry
                readonly property bool existing: entry.original !== ""
                readonly property bool changeable: !existing || root.editor.alterColumns
                readonly property string label: entry.name !== "" ? entry.name : qsTr("column %1").arg(index + 1)
                readonly property alias firstField: columnName
                readonly property alias typeField: columnType
                readonly property alias defaultField: columnDefault
                readonly property alias notNullBox: columnNotNull
                readonly property alias keyBox: columnKey
                readonly property alias removeButton: columnRemove

                Layout.fillWidth: true
                spacing: Theme.spacing

                Field {
                    id: columnName

                    share: 3
                    accessibleName: qsTr("Name of column %1").arg(column.index + 1)
                    placeholderText: qsTr("Name")
                    text: column.entry.name
                    onTextEdited: root.editor.columns.set(column.index, "name", text)
                }

                Field {
                    id: columnType

                    share: 3
                    accessibleName: qsTr("Type of %1").arg(column.label)
                    placeholderText: qsTr("Type")
                    enabled: column.changeable
                    text: column.entry.type
                    onTextEdited: root.editor.columns.set(column.index, "type", text)
                }

                Field {
                    id: columnDefault

                    share: 2
                    accessibleName: qsTr("Default value of %1").arg(column.label)
                    accessibleDescription: qsTr("An SQL expression: text goes between single quotes")
                    placeholderText: qsTr("Default")
                    enabled: column.changeable
                    text: column.entry.defaultValue
                    onTextEdited: root.editor.columns.set(column.index, "defaultValue", text)
                }

                QCheckBox {
                    id: columnNotNull

                    Layout.alignment: Qt.AlignTop
                    text: "NOT NULL"
                    Accessible.name: qsTr("%1 is NOT NULL").arg(column.label)
                    // A key column is always NOT NULL.
                    enabled: column.changeable && !column.entry.primaryKey
                    checked: column.entry.notNull
                    onToggled: root.editor.columns.set(column.index, "notNull", checked)
                }

                QCheckBox {
                    id: columnKey

                    Layout.alignment: Qt.AlignTop
                    text: qsTr("Key")
                    Accessible.name: qsTr("%1 is part of the primary key").arg(column.label)
                    enabled: root.editor.alterConstraints
                    checked: column.entry.primaryKey
                    onToggled: root.editor.setPrimaryKey(column.index, checked)
                }

                IconButton {
                    id: columnRemove

                    Layout.alignment: Qt.AlignTop
                    iconGlyph: Icons.trash2
                    accessibleName: qsTr("Remove %1").arg(column.label)
                    onClicked: root.removeRow(root.editor.columns, column.index, qsTr("%1 removed").arg(column.label), addColumn)
                }
            }
        }

        QButton {
            id: addColumn

            text: qsTr("Add column")
            iconGlyph: Icons.plus
            onClicked: {
                root.editor.addColumn();
                root.focusRow(columnRepeater, columnRepeater.count - 1);
            }
        }

        // ---- indexes ----
        Heading {
            Layout.fillWidth: true
            level: 3
            text: qsTr("Indexes")
        }

        Label {
            text: root.changing ? qsTr("Separate the columns with commas. An index that already exists can be removed, not changed.") : qsTr("Separate the columns with commas.")
        }

        Repeater {
            id: indexRepeater

            model: root.editor.indexes

            delegate: RowLayout {
                id: indexRow

                required property int index
                required property var entry
                readonly property bool existing: entry.source >= 0
                readonly property string label: entry.name !== "" ? qsTr("index %1").arg(entry.name) : qsTr("new index")
                readonly property alias firstField: indexName
                readonly property alias columnsField: indexColumns
                readonly property alias uniqueBox: indexUnique
                readonly property alias removeButton: indexRemove

                Layout.fillWidth: true
                spacing: Theme.spacing

                Field {
                    id: indexName

                    share: 3
                    accessibleName: qsTr("Name of the index")
                    placeholderText: qsTr("Name")
                    readOnly: indexRow.existing
                    text: indexRow.entry.name
                    onTextEdited: root.editor.indexes.set(indexRow.index, "name", text)
                }

                Field {
                    id: indexColumns

                    share: 5
                    accessibleName: qsTr("Columns of the %1").arg(indexRow.label)
                    placeholderText: qsTr("Columns")
                    readOnly: indexRow.existing
                    text: indexRow.entry.columns
                    onTextEdited: root.editor.indexes.set(indexRow.index, "columns", text)
                }

                QCheckBox {
                    id: indexUnique

                    Layout.alignment: Qt.AlignTop
                    text: qsTr("Unique")
                    Accessible.name: qsTr("The %1 is unique").arg(indexRow.label)
                    enabled: !indexRow.existing
                    checked: indexRow.entry.unique
                    onToggled: root.editor.indexes.set(indexRow.index, "unique", checked)
                }

                IconButton {
                    id: indexRemove

                    Layout.alignment: Qt.AlignTop
                    iconGlyph: Icons.trash2
                    accessibleName: qsTr("Remove %1").arg(indexRow.label)
                    enabled: indexRow.entry.removable
                    onClicked: root.removeRow(root.editor.indexes, indexRow.index, qsTr("%1 removed").arg(indexRow.label), addIndex)
                }
            }
        }

        QButton {
            id: addIndex

            text: qsTr("Add index")
            iconGlyph: Icons.plus
            onClicked: {
                root.editor.addIndex();
                root.focusRow(indexRepeater, indexRepeater.count - 1);
            }
        }

        // ---- foreign keys ----
        Heading {
            Layout.fillWidth: true
            level: 3
            text: qsTr("Foreign keys")
        }

        Label {
            text: qsTr("The columns here, the table they point to and its columns (empty = its primary key).")
        }

        Repeater {
            id: keyRepeater

            model: root.editor.foreignKeys

            delegate: RowLayout {
                id: keyRow

                required property int index
                required property var entry
                readonly property bool existing: entry.source >= 0
                readonly property string label: entry.columns !== "" ? qsTr("foreign key of %1").arg(entry.columns) : qsTr("new foreign key")
                readonly property alias firstField: keyColumns
                readonly property alias targetCombo: keyTarget
                readonly property alias targetColumnsField: keyTargetColumns
                readonly property alias removeButton: keyRemove

                Layout.fillWidth: true
                spacing: Theme.spacing

                Field {
                    id: keyColumns

                    share: 3
                    accessibleName: qsTr("Columns of the foreign key")
                    placeholderText: qsTr("Columns")
                    readOnly: keyRow.existing
                    text: keyRow.entry.columns
                    onTextEdited: root.editor.foreignKeys.set(keyRow.index, "columns", text)
                }

                Icon {
                    Layout.alignment: Qt.AlignTop
                    Layout.topMargin: Theme.spacing
                    text: Icons.arrowRight
                    color: Theme.fgMuted
                }

                Field {
                    share: 3
                    visible: keyRow.existing
                    accessibleName: qsTr("Table the %1 points to").arg(keyRow.label)
                    readOnly: true
                    text: keyRow.entry.targetText
                }

                QComboBox {
                    id: keyTarget

                    Layout.fillWidth: true
                    Layout.preferredWidth: 0
                    Layout.horizontalStretchFactor: 3
                    Layout.alignment: Qt.AlignTop
                    visible: !keyRow.existing
                    accessibleName: qsTr("Table the %1 points to").arg(keyRow.label)
                    model: [qsTr("(this table)")].concat(root.editor.targets)
                    currentIndex: keyRow.entry.target
                    displayText: currentIndex < 0 ? qsTr("Choose a table") : currentText
                    onActivated: index => root.editor.foreignKeys.set(keyRow.index, "target", index)
                }

                Field {
                    id: keyTargetColumns

                    share: 3
                    accessibleName: qsTr("Columns the %1 points to").arg(keyRow.label)
                    accessibleDescription: qsTr("Empty means its primary key")
                    placeholderText: qsTr("Primary key")
                    readOnly: keyRow.existing
                    text: keyRow.entry.targetColumns
                    onTextEdited: root.editor.foreignKeys.set(keyRow.index, "targetColumns", text)
                }

                IconButton {
                    id: keyRemove

                    Layout.alignment: Qt.AlignTop
                    iconGlyph: Icons.trash2
                    accessibleName: qsTr("Remove %1").arg(keyRow.label)
                    enabled: keyRow.entry.removable
                    onClicked: root.removeRow(root.editor.foreignKeys, keyRow.index, qsTr("%1 removed").arg(keyRow.label), addKey)
                }
            }
        }

        QButton {
            id: addKey

            text: qsTr("Add foreign key")
            iconGlyph: Icons.plus
            enabled: root.editor.alterConstraints
            Accessible.description: enabled ? "" : qsTr("This engine cannot add foreign keys to a table that already exists")
            onClicked: {
                root.editor.addForeignKey();
                root.focusRow(keyRepeater, keyRepeater.count - 1);
            }
        }
    }
}
