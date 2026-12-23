pragma ComponentBehavior: Bound
import QtQuick
import Quarry.Controls

// Help for the filter condition of a data tab: the columns that match the word being typed, in a
// list under the field, and a column header dragged onto the field. It covers the data tab and
// takes no pointer or focus of its own: the field keeps both.
Item {
    id: root

    required property var field // the filter QTextField
    required property var results // ResultTableModel
    // A column name as the condition must spell it (quoted when the engine needs it).
    property var quote: name => name

    property var matches: [] // [{name, type}]
    property int current: 0
    property int wordStart: 0
    readonly property bool open: matches.length > 0
    property point listAt: Qt.point(0, 0)
    // The column being dragged ("" = none) and where the pointer is.
    property string dragged: ""
    property point dragAt: Qt.point(0, 0)
    readonly property bool overField: {
        if (dragged === "" || !field.enabled)
            return false;
        const p = root.mapToItem(field, dragAt.x, dragAt.y);
        return p.x >= 0 && p.y >= 0 && p.x < field.width && p.y < field.height;
    }

    readonly property alias list: list

    function close() {
        matches = [];
    }

    // The identifier that ends at the cursor, "" inside a quoted text.
    function wordAtCursor() {
        const before = field.text.slice(0, field.cursorPosition);
        for (const mark of ["'", "\"", "`"]) {
            if (before.split(mark).length % 2 === 0)
                return "";
        }
        return (before.match(/[A-Za-z_\u00C0-\u024F][A-Za-z0-9_\u00C0-\u024F]*$/) ?? [""])[0];
    }

    function refresh() {
        const word = wordAtCursor().toLowerCase();
        const starts = [];
        const contains = [];
        for (let c = 0; word !== "" && results && c < results.columns; ++c) {
            const name = results.columnName(c);
            const at = name.toLowerCase().indexOf(word);
            // A name typed in full needs no list: Enter applies the filter.
            if (name.toLowerCase() === word)
                return close();
            if (at >= 0)
                (at === 0 ? starts : contains).push({
                    name: name,
                    type: results.nativeType(c)
                });
        }
        wordStart = field.cursorPosition - word.length;
        listAt = field.mapToItem(root, 0, field.height);
        current = 0;
        const next = starts.concat(contains);
        const opened = !open && next.length > 0;
        matches = next;
        if (opened)
            root.Accessible.announce(qsTr("%n column suggestion(s)", "", next.length));
    }

    function move(step) {
        current = (current + step + matches.length) % matches.length;
        list.positionViewAtIndex(current, ListView.Contain);
        root.Accessible.announce(matches[current].name);
    }

    function accept(index) {
        const name = quote(matches[index].name);
        field.remove(wordStart, field.cursorPosition);
        field.insert(wordStart, name);
        close();
    }

    // For the field's key handler; true when the list took the key.
    function handleKey(event) {
        if (!open)
            return false;
        switch (event.key) {
        case Qt.Key_Down:
            move(1);
            return true;
        case Qt.Key_Up:
            move(-1);
            return true;
        case Qt.Key_Return:
        case Qt.Key_Enter:
        case Qt.Key_Tab:
            accept(current);
            return true;
        case Qt.Key_Escape:
            close();
            return true;
        }
        return false;
    }

    // "column = " for the user to finish: at `position` when the condition waits for one there,
    // else after what is written, joined with AND.
    function addCondition(name, position) {
        const condition = quote(name) + " = ";
        const text = field.text;
        const at = position === undefined || position < 0 ? text.length : position;
        const before = text.slice(0, at);
        const rest = text.slice(at);
        close();
        field.forceActiveFocus(Qt.OtherFocusReason);
        if (text.trim() === "") {
            field.text = condition;
        } else if (/(\b(and|or|not)|\()\s*$/i.test(before) && /^\s*\)?\s*$/.test(rest)) {
            const head = before.replace(/\s*$/, before.trim().endsWith("(") ? "" : " ");
            field.text = head + condition + rest.trim();
            field.cursorPosition = head.length + condition.length;
            return;
        } else {
            field.text = text.replace(/\s+$/, "") + " AND " + condition;
        }
        field.cursorPosition = field.text.length;
    }

    function drag(name, scenePoint) {
        close();
        dragged = name;
        dragAt = mapFromItem(null, scenePoint.x, scenePoint.y);
    }

    function drop(scenePoint) {
        const name = dragged;
        dragAt = mapFromItem(null, scenePoint.x, scenePoint.y);
        const inside = overField;
        dragged = "";
        if (name !== "" && inside) {
            const p = field.mapFromItem(root, dragAt.x, dragAt.y);
            addCondition(name, field.positionAt(p.x, p.y));
        }
    }

    Connections {
        target: root.field

        function onCursorPositionChanged() {
            if (root.open)
                root.refresh();
        }

        function onActiveFocusChanged() {
            if (!root.field.activeFocus)
                root.close();
        }

        function onTextChanged() {
            if (root.field.text === "")
                root.close();
        }
    }

    // The field under a dragged column.
    Rectangle {
        readonly property point at: root.overField ? root.field.mapToItem(root, 0, 0) : Qt.point(0, 0)

        visible: root.overField
        x: at.x
        y: at.y
        width: root.field.width
        height: root.field.height
        color: "transparent"
        border.width: Theme.focusRingWidth
        border.color: Theme.accent
    }

    // The name that follows the pointer.
    Rectangle {
        objectName: "columnGhost"
        visible: root.dragged !== ""
        x: root.dragAt.x + Theme.spacing
        y: root.dragAt.y + Theme.spacing
        width: ghost.implicitWidth + Theme.spacing * 2
        height: ghost.implicitHeight + Theme.spacing
        color: Theme.bgRaised
        border.width: Theme.borderWidth
        border.color: Theme.borderStrong

        Text {
            id: ghost

            anchors.centerIn: parent
            text: root.dragged
            textFormat: Text.PlainText
            font.pointSize: Theme.fontSize
            color: Theme.fgDefault
        }
    }

    Rectangle {
        visible: root.open
        x: Math.max(0, Math.min(root.listAt.x, root.width - width))
        y: root.listAt.y
        width: Math.min(Theme.controlHeight * 12, root.width)
        height: Math.min(root.matches.length, 8) * Theme.controlHeight + Theme.borderWidth * 2
        color: Theme.bgRaised
        border.width: Theme.borderWidth
        border.color: Theme.borderStrong

        ListView {
            id: list

            objectName: "filterSuggestions"
            anchors.fill: parent
            anchors.margins: Theme.borderWidth
            clip: true
            model: root.matches
            currentIndex: root.current
            Accessible.role: Accessible.List
            Accessible.name: qsTr("Column suggestions")

            delegate: Rectangle {
                id: entry

                required property int index
                required property var modelData

                width: list.width
                height: Theme.controlHeight
                color: index === root.current ? Theme.selectionBg : "transparent"
                Accessible.role: Accessible.ListItem
                Accessible.name: modelData.name + ", " + modelData.type
                Accessible.selected: index === root.current

                Text {
                    anchors.left: parent.left
                    anchors.right: kind.left
                    anchors.margins: Theme.spacing
                    anchors.verticalCenter: parent.verticalCenter
                    elide: Text.ElideRight
                    textFormat: Text.PlainText
                    text: entry.modelData.name
                    font.pointSize: Theme.fontSize
                    color: entry.index === root.current ? Theme.selectionFg : Theme.fgDefault
                }

                Text {
                    id: kind

                    anchors.right: parent.right
                    anchors.margins: Theme.spacing
                    anchors.verticalCenter: parent.verticalCenter
                    textFormat: Text.PlainText
                    text: entry.modelData.type
                    font.pointSize: Theme.fontSize
                    color: entry.index === root.current ? Theme.selectionFg : Theme.fgMuted
                }

                TapHandler {
                    onTapped: root.accept(entry.index)
                }
            }
        }
    }
}
