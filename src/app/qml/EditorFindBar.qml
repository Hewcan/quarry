pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import Quarry.Controls

// Find and replace of the SQL editor (H25): Mod+F opens it with the replace row folded unless it was
// left open the last time; a button shows and folds that row.
// It floats over the top of the editor and takes the focus while it is open; Esc closes it and
// gives the focus back to the text. The search itself is quarry::searchText (core), reached through
// the editor's SqlDocument; this file only holds the state and the keys.
//
// Keys in the find field: Enter next match, Shift+Enter previous. In the replace field: Enter
// replaces the current match and moves to the next, Mod+Enter replaces all.
// Every change of the text or of an option searches again and announces the count.
Rectangle {
    id: root

    required property var editor // SqlEditor

    readonly property alias findField: findInput
    readonly property alias replaceField: replaceInput
    property bool replaceMode: false
    property int count: 0
    property int index: 0
    property string error: ""
    // The last thing said to the screen reader (tests read it).
    property string lastAnnouncement: ""
    readonly property bool canReplace: !editor.readOnly && count > 0

    visible: false
    z: 5
    color: Theme.bgRaised
    border.width: Theme.borderWidth
    border.color: Theme.borderStrong
    implicitHeight: column.implicitHeight + Theme.spacing * 2
    height: implicitHeight

    function say(text) {
        lastAnnouncement = text;
        editor.say(text);
    }

    function summary() {
        if (error !== "")
            return qsTr("Invalid regular expression: %1").arg(error);
        if (findInput.text === "")
            return "";
        if (count === 0)
            return qsTr("No matches");
        return qsTr("Match %1 of %n", "", count).arg(index);
    }

    // Opens the bar (Mod+F). A one-line selection becomes the text to find.
    function open() {
        replaceMode = !editor.readOnly && String(LayoutStore.value("findReplaceOpen", false)) === "true";
        const edit = editor.edit;
        const selected = edit.selectedText;
        visible = true;
        if (selected !== "" && selected.indexOf("\n") < 0 && selected.indexOf(" ") < 0)
            findInput.text = selected;
        search(false);
        findInput.forceActiveFocus(Qt.ShortcutFocusReason);
        findInput.selectAll();
    }

    function close() {
        visible = false;
        editor.edit.forceActiveFocus(Qt.OtherFocusReason);
    }

    // Looks for the text again from the start of the selection; `announce` says the result.
    function search(announce) {
        const edit = editor.edit;
        const r = editor.document.find(findInput.text, caseBox.checked, wordBox.checked, regexBox.checked, edit.selectionStart, true);
        apply(r, announce);
    }

    // Moves to the next (or previous) match after the selection.
    function step(forward) {
        const edit = editor.edit;
        const from = forward ? edit.selectionEnd : edit.selectionStart;
        apply(editor.document.find(findInput.text, caseBox.checked, wordBox.checked, regexBox.checked, from, forward), true);
    }

    function apply(r, announce) {
        count = r.count;
        index = r.index;
        error = r.error;
        if (r.index > 0)
            editor.edit.select(r.start, r.start + r.length);
        if (announce)
            say(summary() !== "" ? summary() : qsTr("Type to search"));
    }

    function replaceCurrent() {
        if (!canReplace)
            return;
        const edit = editor.edit;
        const next = editor.document.replaceMatch(findInput.text, replaceInput.text, caseBox.checked, wordBox.checked, regexBox.checked, edit.selectionStart, edit.selectionEnd - edit.selectionStart);
        if (next >= 0) {
            edit.cursorPosition = next;
            search(false);
            say(count > 0 ? qsTr("Replaced. %1").arg(summary()) : qsTr("Replaced. No more matches"));
        } else {
            step(true);
        }
    }

    function replaceEverything() {
        if (!canReplace)
            return;
        const r = editor.document.replaceAll(findInput.text, replaceInput.text, caseBox.checked, wordBox.checked, regexBox.checked);
        search(false);
        say(qsTr("Replaced %n occurrence(s)", "", r.count));
    }

    ColumnLayout {
        id: column

        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.margins: Theme.spacing
        spacing: Theme.spacing

        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.spacing

            IconButton {
                objectName: "replaceToggle"
                accessibleName: root.replaceMode ? qsTr("Hide replace") : qsTr("Show replace")
                iconGlyph: root.replaceMode ? Icons.chevronDown : Icons.chevronRight
                visible: !root.editor.readOnly
                onClicked: {
                    root.replaceMode = !root.replaceMode;
                    LayoutStore.setValue("findReplaceOpen", root.replaceMode);
                }
            }

            QTextField {
                id: findInput

                Layout.fillWidth: true
                accessibleName: qsTr("Find")
                placeholderText: qsTr("Find")
                onTextChanged: if (root.visible)
                    root.search(true)
                Keys.onReturnPressed: event => {
                    root.step(!(event.modifiers & Qt.ShiftModifier));
                    event.accepted = true;
                }
                Keys.onEnterPressed: event => {
                    root.step(!(event.modifiers & Qt.ShiftModifier));
                    event.accepted = true;
                }
                Keys.onEscapePressed: event => {
                    root.close();
                    event.accepted = true;
                }
            }

            Text {
                text: root.summary()
                color: root.error !== "" ? Theme.danger : Theme.fgMuted
                font.pointSize: Theme.fontSize
                elide: Text.ElideRight
                Layout.maximumWidth: Theme.controlHeight * 8
                // Said through announce() on every change; reading it again is noise.
                Accessible.ignored: true
            }

            IconButton {
                accessibleName: qsTr("Previous match")
                iconGlyph: Icons.arrowUp
                enabled: root.count > 0
                onClicked: root.step(false)
            }

            IconButton {
                accessibleName: qsTr("Next match")
                iconGlyph: Icons.arrowDown
                enabled: root.count > 0
                onClicked: root.step(true)
            }

            QCheckBox {
                id: caseBox

                text: qsTr("Match case")
                onToggled: root.search(true)
            }

            QCheckBox {
                id: wordBox

                text: qsTr("Whole word")
                onToggled: root.search(true)
            }

            QCheckBox {
                id: regexBox

                text: qsTr("Regex")
                Accessible.description: qsTr("Regular expression")
                onToggled: root.search(true)
            }

            IconButton {
                accessibleName: qsTr("Close find")
                iconGlyph: Icons.x
                onClicked: root.close()
            }
        }

        RowLayout {
            Layout.fillWidth: true
            visible: root.replaceMode
            spacing: Theme.spacing

            QTextField {
                id: replaceInput

                Layout.fillWidth: true
                accessibleName: qsTr("Replace with")
                placeholderText: qsTr("Replace with")
                // Ctrl+Enter is also "run the statement" of the window: here it replaces all.
                Keys.onShortcutOverride: event => {
                    if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter) && (event.modifiers & Qt.ControlModifier))
                        event.accepted = true;
                }
                Keys.onReturnPressed: event => {
                    if (event.modifiers & Qt.ControlModifier)
                        root.replaceEverything();
                    else
                        root.replaceCurrent();
                    event.accepted = true;
                }
                Keys.onEnterPressed: event => {
                    if (event.modifiers & Qt.ControlModifier)
                        root.replaceEverything();
                    else
                        root.replaceCurrent();
                    event.accepted = true;
                }
                Keys.onEscapePressed: event => {
                    root.close();
                    event.accepted = true;
                }
            }

            QButton {
                text: qsTr("Replace")
                enabled: root.canReplace
                onClicked: root.replaceCurrent()
            }

            QButton {
                text: qsTr("Replace all")
                enabled: root.canReplace
                onClicked: root.replaceEverything()
            }
        }
    }
}
