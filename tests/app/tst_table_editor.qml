import QtQuick
import QtTest
import Quarry.Controls

// The table editor (H31) on the application window, with the real SQLite plugin: "New table…" with the
// keyboard, the limits of SQLite in "Edit table…", the review (what runs, the columns that are lost),
// the connection name in production, the question before losing the form, and Spanish.
TestCase {
    id: testCase

    property var shell: null
    property int fileCounter: 0

    name: "TableEditor"
    when: windowShown
    width: 1100
    height: 760
    visible: true

    A11y {
        id: walker
    }

    Component {
        id: spyComp

        SignalSpy {}
    }

    function dialog() {
        return shell.tableEditorDialog;
    }

    function model() {
        return shell.connections.model;
    }

    function tree() {
        return shell.sidebar.tree;
    }

    // An open connection to a new SQLite file, selected in the tree.
    function connect(production) {
        const path = testTempDir + "/table-editor-" + (++fileCounter) + ".db";
        const spy = createTemporaryObject(spyComp, testCase, {
            target: shell.connections,
            signalName: "connectionSaved"
        });
        if (production) {
            a11yProbe.writeFile(path, "");
            shell.connections.prepare("");
            tryVerify(() => {
                shell.connections.form.setValue(0, path);
                return shell.connections.form.valid;
            });
            verify(shell.connections.save({
                "providerId": "sqlite",
                "name": "Live",
                "production": true
            }));
        } else {
            shell.connections.openSqliteFile(Qt.url("file:///" + path));
        }
        tryCompare(spy, "count", 1);
        tryVerify(() => tree() !== null && tree().rows >= 1, 20000);
        shell.focusRegion(0);
        keyClick(Qt.Key_Home);
        keyClick(Qt.Key_Right);
        tryVerify(() => shell.newTableScope !== null, 20000);
    }

    function openWith(command) {
        verify(CommandRegistry.find(command).enabled);
        CommandRegistry.trigger(command);
        tryVerify(() => dialog()?.opened, 10000);
        tryVerify(() => dialog().editor.state === "ready", 10000);
        tryVerify(() => dialog().form.nameField.activeFocus);
    }

    function typeText(text) {
        for (const ch of text)
            keyClick(ch);
    }

    // people(id, name) with a row, made with the dialog itself, selected in the tree at the end.
    function createPeople() {
        openWith("table.create");
        const d = dialog();
        typeText("people");
        compare(d.editor.tableName, "people");
        d.form.addColumnButton.forceActiveFocus(Qt.TabFocusReason);
        keyClick(Qt.Key_Space);
        tryVerify(() => d.form.columnRows.count === 2 && d.form.columnRows.itemAt(1).firstField.activeFocus);
        typeText("name");
        keyClick(Qt.Key_Tab);
        verify(d.form.columnRows.itemAt(1).typeField.activeFocus);
        typeText("text");
        d.reviewButton.forceActiveFocus(Qt.TabFocusReason);
        keyClick(Qt.Key_Space);
        tryVerify(() => d.reviewing);
        verify(d.list.activeFocus, "the statements can be read with the keyboard");
        compare(d.list.count, 1);
        compare(d.list.model[0].sql, d.editor.statements[0]);
        if (d.editor.production) {
            verify(!d.applyButton.enabled);
            d.nameInput.field.forceActiveFocus(Qt.TabFocusReason);
            typeText("live");
            verify(!d.applyButton.enabled, "capitals count");
            d.nameInput.clear();
            typeText("Live");
        }
        verify(d.applyButton.enabled);
        d.applyButton.forceActiveFocus(Qt.TabFocusReason);
        keyClick(Qt.Key_Space);
        tryVerify(() => !d.visible, 10000);
        // The tree shows it and has the focus.
        tryVerify(() => shell.sidebar.currentObject.name === "people", 10000);
        tryVerify(() => tree().activeFocus);
    }

    function initTestCase() {
        const comp = Qt.createComponent(Qt.resolvedUrl("../../src/app/qml/MainWindow.qml"));
        compare(comp.status, Component.Ready, comp.errorString());
        shell = comp.createObject(testCase, {
            width: testCase.width,
            height: testCase.height,
            databasePath: testTempDir + "/table-editor.db",
            providerDirectory: testPluginDir
        });
        verify(shell !== null);
        tryVerify(() => !model().loading, 10000);
        tryVerify(() => shell.editorTabs.loaded, 10000);
    }

    function init() {
        Language.choice = Language.Choice.English;
    }

    function cleanup() {
        Language.choice = Language.Choice.English;
        Theme.resetZoom();
        if (dialog()?.visible) {
            dialog().close();
            tryVerify(() => !dialog().visible);
        }
        while (shell.editorTabs.count > 0)
            shell.editorTabs.closeTab(0);
        for (let i = model().count - 1; i >= 0; --i)
            shell.connections.remove(model().get(i).connectionId);
        tryCompare(model(), "count", 0);
    }

    function test_withoutAConnectionThereIsNothingToEdit() {
        for (const id of ["table.create", "table.edit"]) {
            verify(!CommandRegistry.find(id).enabled);
            verify(CommandRegistry.find(id).disabledReason !== "");
        }
    }

    function test_createThenEdit() {
        connect(false);
        createPeople();

        // SQLite: the limits are said and what it cannot change is off.
        openWith("table.edit");
        const d = dialog();
        verify(d.title.includes("people"));
        verify(d.form.limitsText.visible);
        verify(d.form.limitsText.text.includes("NOT NULL"));
        const id = d.form.columnRows.itemAt(0);
        verify(id.firstField.enabled);
        verify(!id.typeField.enabled);
        verify(!id.defaultField.enabled);
        verify(!id.notNullBox.enabled);
        verify(!id.keyBox.enabled);
        verify(!d.form.addForeignKeyButton.enabled);
        verify(d.form.addForeignKeyButton.Accessible.description !== "");
        d.form.addIndexButton.clicked();
        d.form.addColumnButton.clicked();
        compare(walker.problems(d.contentItem), []);
        compare(walker.dialogProblems(d), []);

        // What is missing is said, and the form stays.
        d.review();
        verify(!d.reviewing);
        verify(d.errorPanel.visible);
        compare(d.lastAnnouncement, d.editor.errorMessage);
        d.editor.indexes.remove(0);
        d.editor.columns.remove(2);

        // A column goes: the review names it. Back returns to the form.
        const name = d.form.columnRows.itemAt(1);
        name.removeButton.clicked();
        verify(d.form.addColumnButton.activeFocus, "the focus is not lost with the row");
        d.review();
        verify(d.reviewing);
        verify(d.droppedWarning.visible);
        verify(d.droppedWarning.text.includes("name"));
        verify(d.lastAnnouncement.includes("name"));
        compare(walker.problems(d.contentItem), []);
        d.backButton.clicked();
        verify(!d.reviewing);
        verify(d.form.visible);

        // Esc asks before losing the form.
        keyClick(Qt.Key_Escape);
        tryVerify(() => d.discardDialog.opened);
        verify(d.visible);
        d.discardDialog.confirmButton.clicked();
        tryVerify(() => !d.visible);
        compare(d.editor.state, "idle");
    }

    function test_renameFromTheStructureTab() {
        connect(false);
        createPeople();
        CommandRegistry.trigger("table.showStructure");
        const view = () => shell.editorArea.currentStructure;
        tryVerify(() => view()?.info.state === "ready", 15000);
        verify(view().editButton.visible);
        view().editButton.clicked();
        const d = dialog();
        tryVerify(() => d.opened && d.editor.state === "ready", 10000);
        d.editor.tableName = "persons";
        d.review();
        d.apply();
        tryVerify(() => !d.visible, 10000);
        // The tab of the old name gives way to the one of the new name.
        tryVerify(() => view()?.tabTitle === "persons" && view().info.state === "ready", 15000);
        compare(shell.editorTabs.count, 1);
    }

    function test_productionAsksForTheName() {
        connect(true);
        createPeople();
    }

    function test_spanishAndZoom() {
        connect(false);
        Language.choice = Language.Choice.Spanish;
        openWith("table.create");
        const d = dialog();
        compare(d.title, "Tabla nueva en main");
        compare(d.reviewButton.text, "Revisar SQL");
        Theme.zoomIn();
        Theme.zoomIn();
        verify(d.width <= shell.width && d.height <= shell.height);
        compare(walker.problems(d.contentItem), []);
        keyClick(Qt.Key_Escape);
        tryVerify(() => !d.visible, 5000, "an untouched form closes at once");
    }
}
