import QtQuick
import QtTest
import Quarry.Controls

// Saved connections (H1.3): sidebar, connection dialog, delete confirmation, driven the way a
// keyboard-only user would. The database is a temporary one and the SQLite plugin is the real
// one; no test saves a password, so the system keychain is never touched.
TestCase {
    id: testCase

    property var shell: null
    property int fileCounter: 0

    name: "Connections"
    when: windowShown
    width: 900
    height: 700
    visible: true

    A11y {
        id: walker
    }

    // ---- helpers -----------------------------------------------------------------------------

    function overlay() {
        return shell.overlayItem;
    }

    function focused() {
        return testCase.Window.activeFocusItem;
    }

    function model() {
        return shell.connections.model;
    }

    function currentItem() {
        return shell.sidebar.tree.itemAtIndex(shell.sidebar.tree.selectionModel.currentIndex);
    }

    function typeText(text) {
        for (const ch of text)
            keyClick(ch === " " ? Qt.Key_Space : ch);
    }

    function newFile() {
        return testTempDir + "/data-" + (++fileCounter) + ".db";
    }

    function names() {
        const out = [];
        for (let i = 0; i < model().count; ++i)
            out.push(model().get(i).name);
        return out;
    }

    function find(root, pred) {
        return walker.findAll(root, i => i.visible && pred(i))[0];
    }

    function button(text) {
        return find(overlay(), i => i.text === text && i.clicked !== undefined) ?? find(shell, i => i.text === text && i.clicked !== undefined);
    }

    function field(name) {
        return find(overlay(), i => i.accessibleName === name && i.Accessible.role === Accessible.EditableText);
    }

    // Tab until `target` has the focus.
    function tabTo(target) {
        for (let i = 0; i < 60 && !target.activeFocus; ++i)
            keyClick(Qt.Key_Tab);
        verify(target.activeFocus, "Tab never reached " + target);
    }

    // The first phase (engine cards), not yet answered.
    function openPicker() {
        CommandRegistry.trigger("connection.new");
        tryVerify(() => shell.connectionDialog?.opened);
        tryVerify(() => shell.connectionDialog.searchField.activeFocus);
        return shell.connectionDialog;
    }

    // Opens a new connection and picks the engine, which leaves the dialog in the second phase.
    function openNew(engineKey) {
        const dlg = openPicker();
        const card = dlg.catalog.find(c => c.key === (engineKey ?? "sqlite"));
        verify(card !== undefined, "no card for " + engineKey);
        dlg.pickEngine(card);
        tryCompare(dlg, "phase", 1);
        tryVerify(() => dlg.nameField.activeFocus);
        return dlg;
    }

    // The TreeView catches up with the model a pass later (slow CI runners show it): keyboard
    // steps right after a save would otherwise act on the old rows.
    function waitForTreeRoots() {
        tryVerify(() => shell.sidebar.tree !== null && shell.sidebar.tree.rows >= model().count, 20000);
    }

    function addSqlite(file) {
        const spy = createTemporaryObject(spyComp, testCase, {
            target: shell.connections,
            signalName: "connectionSaved"
        });
        shell.connections.openSqliteFile(Qt.url("file:///" + file));
        tryCompare(spy, "count", 1);
        waitForTreeRoots();
        return spy.signalArguments[0][0];
    }

    // A production connection with a color, saved the way the dialog does.
    function addProduction(name, file) {
        shell.connections.prepare("");
        shell.connections.form.setValue(0, file);
        const spy = createTemporaryObject(spyComp, testCase, {
            target: shell.connections,
            signalName: "connectionSaved"
        });
        verify(shell.connections.save({
            "id": "",
            "providerId": "sqlite",
            "name": name,
            "colorIndex": 3,
            "production": true,
            "passwordMode": 1,
            "password": "",
            "passwordTouched": false
        }));
        tryCompare(spy, "count", 1);
        waitForTreeRoots();
        return spy.signalArguments[0][0];
    }

    function closeOverlays() {
        for (const d of [shell.connectionDialog, shell.deleteDialog, shell.filePicker, shell.migrationSettingsDialog])
            if (d && d.visible) {
                tryVerify(() => d.opened || !d.visible);
                d.close();
            }
        tryVerify(() => ![shell.connectionDialog, shell.deleteDialog, shell.filePicker, shell.migrationSettingsDialog].some(d => d && d.visible), 5000);
    }

    function removeAll() {
        for (let i = model().count - 1; i >= 0; --i)
            shell.connections.remove(model().get(i).connectionId);
        for (const f of model().folders)
            shell.connections.removeFolder(f.id);
        tryVerify(() => model().count === 0 && model().folders.length === 0);
    }

    Component {
        id: spyComp

        SignalSpy {}
    }

    function initTestCase() {
        const comp = Qt.createComponent(Qt.resolvedUrl("../../src/app/qml/MainWindow.qml"));
        compare(comp.status, Component.Ready, comp.errorString());
        shell = comp.createObject(testCase, {
            width: testCase.width,
            height: testCase.height,
            databasePath: testTempDir + "/connections.db",
            providerDirectory: testPluginDir
        });
        verify(shell !== null);
        // Nothing has run yet: the list is still loading, and says so accessibly.
        verify(model().loading);
        const loading = find(shell.sidebar, i => i.Accessible.name === "Loading connections…");
        verify(loading !== undefined, "no accessible loading state");
        tryVerify(() => !model().loading, 10000);
    }

    function init() {
        closeOverlays();
        Language.choice = Language.Choice.English;
        removeAll();
        shell.focusRegion(1);
    }

    // ---- empty and populated sidebar ---------------------------------------------------------

    function test_emptyStateAndWalker() {
        compare(model().count, 0);
        const empty = find(shell.sidebar, i => i.title === "No connections yet");
        verify(empty !== undefined);
        verify(button("New connection") !== undefined);
        verify(button("Open SQLite file") !== undefined);
        compare(walker.problems(shell.sidebar), []);
        compare(shell.sidebar.defaultFocus, shell.sidebar.newButton);
        for (const id of ["connection.edit", "connection.duplicate", "connection.delete"])
            compare(CommandRegistry.find(id).enabled, false, id);
    }

    function test_populatedSidebarIsLabelledAndSelectable() {
        addSqlite(newFile());
        const prod = addProduction("Shop", newFile());
        tryCompare(model(), "count", 2);
        compare(walker.problems(shell.sidebar), []);
        shell.sidebar.selectId(prod);
        tryVerify(() => shell.sidebar.hasCurrent);
        tryVerify(() => currentItem() !== null);
        const item = currentItem();
        compare(item.Accessible.role, Accessible.TreeItem);
        // name, engine, color name and "production": never color or the badge alone
        compare(item.Accessible.name, "Shop, SQLite, Purple, production");
        verify(item.Accessible.selected);
        verify(find(item, i => i.text === "PRODUCTION") !== undefined);
        compare(shell.sidebar.tree.Accessible.role, Accessible.Tree);
        // level and position are said in words (Qt has no level/position-in-set properties)
        compare(item.Accessible.description, "Not connected, " + model().get(model().indexOf(prod)).summary + ", level 1, 2 of 2");
        compare(item.Accessible.expandable, true);
        compare(item.Accessible.expanded, false);

        // The status bar names the selection and marks production with text.
        const status = shell.regions[3];
        verify(find(status, i => i.text === "Selected: Shop") !== undefined);
        verify(find(status, i => i.text === "PRODUCTION") !== undefined);
        verify(status.defaultFocus.Accessible.name.includes("Not connected"));
        verify(status.defaultFocus.Accessible.name.includes("Shop"));
        verify(status.defaultFocus.Accessible.name.includes("production"));
        for (const id of ["connection.edit", "connection.duplicate", "connection.delete"])
            compare(CommandRegistry.find(id).enabled, true, id);
    }

    // Regression (QUA-57): rows with wrapped texts must neither overlap nor leave gaps.
    function test_rowsWithLongNamesDoNotOverlapOrLeaveGaps() {
        addProduction("A very long connection name that has to wrap onto several lines in the narrow sidebar of the window", newFile());
        addProduction("Short", newFile());
        tryCompare(model(), "count", 2);
        const tree = shell.sidebar.tree;
        tryVerify(() => tree.rows >= 2 && tree.itemAtIndex(tree.index(1, 0)) !== null);
        const check = () => {
            let prev = null;
            for (let r = 0; r < tree.rows; ++r) {
                const item = tree.itemAtIndex(tree.index(r, 0));
                if (item === null)
                    return false;
                if (Math.abs(item.height - item.implicitHeight) > 1)
                    return false;
                if (prev !== null && Math.abs(item.y - (prev.y + prev.height)) > 1)
                    return false;
                prev = item;
            }
            return true;
        };
        tryVerify(check, 5000, "rows overlap or leave gaps");
        // Both rows are production connections, so only the long name can make the first taller.
        verify(tree.itemAtIndex(tree.index(0, 0)).height > tree.itemAtIndex(tree.index(1, 0)).height);
    }

    function test_arrowKeysMoveTheSelection() {
        addSqlite(newFile());
        addSqlite(newFile());
        tryCompare(model(), "count", 2);
        shell.sidebar.tree.goTo(0);
        shell.focusRegion(0);
        verify(shell.sidebar.tree.activeFocus);
        compare(shell.sidebar.tree.cursorRow(), 0);
        keyClick(Qt.Key_Down);
        compare(shell.sidebar.tree.cursorRow(), 1);
        keyClick(Qt.Key_Up);
        compare(shell.sidebar.tree.cursorRow(), 0);
        keyClick(Qt.Key_End);
        compare(shell.sidebar.tree.cursorRow(), 1);
        keyClick(Qt.Key_Home);
        compare(shell.sidebar.tree.cursorRow(), 0);
    }

    function test_contextMenuByKeyboard() {
        addSqlite(newFile());
        shell.focusRegion(0);
        keyClick(Qt.Key_F10, Qt.ShiftModifier);
        const menu = shell.sidebar.menu;
        tryVerify(() => menu.opened);
        // "Migrations…" is there for a SQLite connection: its one database holds the settings.
        // "Show structure" is only for a table or view: a connection has none.
        // The database tools (H14) go between flat separators, for the engines that have them:
        // SQLite does. "Delete" is always last, after an always-visible separator.
        // "Server sessions…" (H32) is not for SQLite: it has none. "Edit table…" and "New table…"
        // (H31) are hidden here.
        compare(menu.count, 15);
        compare([0, 1, 2, 3, 4, 5, 9, 10, 11, 13, 14].map(i => menu.itemAt(i).text), ["Edit", "Duplicate", "Reconnect", "Disconnect", "Migrations…", "Show structure", "Dump…", "Restore…", "Server sessions…", "Move to folder…", "Delete"]);
        compare(menu.itemAt(13).enabled, false, "there are no folders to move it to");
        compare(menu.itemAt(4).visible, true);
        compare(menu.itemAt(5).visible, false);
        compare([6, 7].map(i => menu.itemAt(i).visible), [false, false]);
        compare([8, 9, 10, 11, 12, 13].map(i => menu.itemAt(i).visible), [true, true, true, false, true, true]);
        compare(menu.itemAt(5).shortcutText, CommandRegistry.displayShortcut("Ctrl+Shift+U"));
        compare(menu.itemAt(14).shortcutText, CommandRegistry.displayShortcut("Delete"));
        compare(menu.itemAt(14).Accessible.description, CommandRegistry.displayShortcut("Delete"));
        compare(menu.itemAt(3).enabled, false, "nothing to disconnect yet");
        keyClick(Qt.Key_Escape);
        tryVerify(() => !menu.visible);
        tryVerify(() => shell.sidebar.tree.activeFocus);
    }

    // ---- the keyboard-only flow --------------------------------------------------------------

    function test_keyboardOnlyFlow() {
        const path = newFile();
        // New connection (Mod+Shift+N), name, file
        keyClick(Qt.Key_N, Qt.ControlModifier | Qt.ShiftModifier);
        tryVerify(() => shell.connectionDialog?.opened);
        const dlg = shell.connectionDialog;
        // First phase: only its tab; Tab reaches the cards, Enter picks the highlighted one
        tryVerify(() => dlg.searchField.activeFocus);
        compare(dlg.phase, 0);
        compare(dlg.tabPhases, [0]);
        compare(dlg.nextButton.enabled, false);
        compare(dlg.backButton.enabled, false);
        typeText("sqli");
        compare(dlg.shownCatalog.length, 1);
        tabTo(dlg.cardGrid);
        keyClick(Qt.Key_Return);
        tryCompare(dlg, "phase", 1);
        compare(dlg.engineName(), "SQLite");
        compare(dlg.tabPhases, [0, 1, 2]);
        tryVerify(() => dlg.nameField.activeFocus);
        compare(dlg.saveButton.enabled, false);
        compare(dlg.nextButton.enabled, false);
        compare(dlg.backButton.enabled, true);
        compare(dlg.saveButton.Accessible.description, "Enter a name to save.");
        typeText("Flow DB");
        compare(dlg.profileName, "Flow DB");
        compare(dlg.saveButton.Accessible.description, "Fill in the required fields to save.");
        keyClick(Qt.Key_Tab);
        const file = field("Database file (or :memory:)");
        verify(file.activeFocus, "Tab from Name must reach the first field");
        typeText(path);
        compare(dlg.saveButton.enabled, true);

        // Test connection: busy state, then the success message, announced
        tabTo(dlg.testButton);
        keyClick(Qt.Key_Return);
        tryCompare(shell.connections, "testState", "success", 15000);
        verify(shell.connections.testMessage.startsWith("Connected to SQLite"), shell.connections.testMessage);
        tryVerify(() => dlg.lastAnnouncement.startsWith("Connected to SQLite"));
        verify(find(overlay(), i => i.text === shell.connections.testMessage) !== undefined);
        // Editing makes the result stale
        file.forceActiveFocus(Qt.TabFocusReason);
        keyClick(Qt.Key_X);
        compare(shell.connections.testState, "idle");
        keyClick(Qt.Key_Backspace);

        // Save
        tabTo(dlg.saveButton);
        keyClick(Qt.Key_Return);
        tryVerify(() => !dlg.visible);
        tryCompare(model(), "count", 1);
        compare(names(), ["Flow DB"]);
        tryCompare(shell.sidebar, "currentName", "Flow DB");
        compare(model().get(0).summary, path.split("/").pop());

        // Edit from the tree's context menu (Enter on a connection now expands it)
        keyClick(Qt.Key_1, Qt.ControlModifier);
        tryVerify(() => shell.sidebar.tree.activeFocus);
        keyClick(Qt.Key_F10, Qt.ShiftModifier);
        tryVerify(() => shell.sidebar.menu.opened);
        keyClick(Qt.Key_Down);
        keyClick(Qt.Key_Return);
        tryVerify(() => shell.connectionDialog.opened && shell.connectionDialog.editing);
        compare(shell.connectionDialog.profileName, "Flow DB");
        compare(field("Database file (or :memory:)").text, path);
        keyClick(Qt.Key_Escape);
        tryVerify(() => !shell.connectionDialog.visible);
        tryVerify(() => shell.sidebar.tree.activeFocus, 5000, "focus must return to the tree");

        // Delete with confirmation: Cancel has the focus, Delete is one Tab away
        keyClick(Qt.Key_Delete);
        tryVerify(() => shell.deleteDialog?.opened);
        tryVerify(() => focused().text === "Cancel");
        compare(shell.deleteDialog.production, false);
        keyClick(Qt.Key_Tab);
        compare(focused().text, "Delete");
        keyClick(Qt.Key_Return);
        tryCompare(model(), "count", 0);
        tryVerify(() => !shell.deleteDialog.visible);
        // The list is gone: the focus did not vanish with it
        tryVerify(() => focused() !== null && shell.regionOf(focused()) >= 0);
    }

    function test_editChangesAreSavedAndSorted() {
        addSqlite(newFile());
        const id = addSqlite(newFile());
        tryCompare(model(), "count", 2);
        shell.sidebar.selectId(id);
        shell.openConnectionDialog(id, false);
        tryVerify(() => shell.connectionDialog.opened);
        const dlg = shell.connectionDialog;
        // Editing skips the engine phase: it starts on the settings of the (fixed) engine
        compare(dlg.phase, 1);
        compare(dlg.tabPhases, [1, 2]);
        compare(dlg.engineName(), "SQLite");
        compare(dlg.backButton.enabled, false);
        dlg.nameField.forceActiveFocus(Qt.TabFocusReason);
        keyClick(Qt.Key_A, Qt.ControlModifier);
        typeText("Zeta");
        keyClick(Qt.Key_Return); // Enter in a field saves when valid
        tryVerify(() => !dlg.visible);
        tryCompare(model(), "count", 2);
        compare(names()[1], "Zeta");
        compare(shell.sidebar.currentName, "Zeta");
    }

    function test_duplicateCommand() {
        const id = addSqlite(newFile());
        shell.sidebar.selectId(id);
        const original = model().get(0).name;
        CommandRegistry.trigger("connection.duplicate");
        tryCompare(model(), "count", 2);
        verify(names().includes(original + " (copy)"), names().join());
        tryCompare(shell.sidebar, "currentName", original + " (copy)");
        verify(model().get(model().indexOf(shell.sidebar.currentId)).connectionId !== id);
    }

    function test_openSqliteFileHandsTheChosenFileToTheController() {
        // The platform dialog is not driven here (tst_mainwindow runs the command itself); this is
        // what its accepted signal does.
        const file = newFile();
        shell.connections.openSqliteFile(Qt.url("file:///" + file));
        tryCompare(model(), "count", 1);
        compare(model().get(0).providerName, "SQLite");
        compare(model().get(0).name, file.split("/").pop());
    }

    // ---- delete confirmation -----------------------------------------------------------------

    function test_deleteConfirmationWalker() {
        const id = addSqlite(newFile());
        shell.sidebar.selectId(id);
        shell.askDelete(id);
        tryVerify(() => shell.deleteDialog.opened);
        compare(walker.problems(overlay()), []);
        verify(find(overlay(), i => i.text !== undefined && String(i.text).includes("Delete the connection")) !== undefined);
        compare(button("Delete").enabled, true);
    }

    function test_productionDeleteRequiresTypingTheName() {
        const id = addProduction("Prod DB", newFile());
        tryCompare(model(), "count", 1);
        shell.sidebar.selectId(id);
        shell.focusRegion(0);
        keyClick(Qt.Key_Delete);
        tryVerify(() => shell.deleteDialog?.opened);
        const dlg = shell.deleteDialog;
        compare(dlg.production, true);
        compare(walker.problems(overlay()), []);
        verify(find(overlay(), i => i.text === "PRODUCTION") !== undefined);
        const del = button("Delete");
        compare(del.enabled, false);
        compare(del.Accessible.description, "Type the connection name to enable Delete");
        tryVerify(() => focused().accessibleName === "Type the connection name to confirm");
        typeText("Prod D"); // incomplete
        compare(del.enabled, false);
        typeText("b"); // wrong case
        compare(del.enabled, false);
        keyClick(Qt.Key_Backspace);
        typeText("B");
        compare(del.enabled, true);
        // Enter in the name field never deletes
        keyClick(Qt.Key_Return);
        wait(100);
        compare(model().count, 1);
        verify(dlg.visible);
        // Esc cancels
        keyClick(Qt.Key_Escape);
        tryVerify(() => !dlg.visible);
        compare(model().count, 1);

        shell.askDelete(id);
        tryVerify(() => shell.deleteDialog.opened);
        typeText("Prod DB");
        compare(button("Delete").enabled, true);
        mouseClick(button("Delete"));
        tryCompare(model(), "count", 0);
    }

    // ---- connection dialog -------------------------------------------------------------------

    function test_dialogWalkerWithEverythingExpanded() {
        const dlg = openNew();
        compare(walker.problems(overlay()), []);
        const advanced = button("Advanced options");
        verify(advanced !== undefined);
        compare(advanced.Accessible.expandable, true);
        compare(advanced.Accessible.expanded, false);
        verify(field("Busy timeout (ms)") === undefined, "advanced fields start collapsed");
        mouseClick(advanced);
        compare(advanced.Accessible.expanded, true);
        verify(field("Busy timeout (ms)") !== undefined);
        verify(find(overlay(), i => i.text === "Open read-only") !== undefined);
        // A failed test adds the error panel; expand its details too
        dlg.nameField.forceActiveFocus(Qt.TabFocusReason);
        typeText("Walk");
        field("Database file (or :memory:)").forceActiveFocus(Qt.TabFocusReason);
        typeText(testTempDir + "/never-walk.db");
        const ro = find(overlay(), i => i.text === "Open read-only");
        ro.forceActiveFocus(Qt.TabFocusReason);
        keyClick(Qt.Key_Space);
        compare(ro.checked, true);
        dlg.testButton.forceActiveFocus(Qt.TabFocusReason);
        keyClick(Qt.Key_Return);
        tryCompare(shell.connections, "testState", "failed", 15000);
        // By keyboard: focusing scrolls the (taller) form to the button; a click at its old place can miss.
        dlg.testError.detailsButton.forceActiveFocus(Qt.TabFocusReason);
        keyClick(Qt.Key_Space);
        tryVerify(() => dlg.testError.detailsText.visible);
        compare(walker.problems(overlay()), []);
        compare(walker.problems(shell), []);
        // every section is present and named
        for (const name of ["Name", "Database file (or :memory:)", "Busy timeout (ms)"])
            verify(find(overlay(), i => i.accessibleName === name) !== undefined, name);
        verify(button("Test connection") !== undefined);
        compare(button("Finish").Accessible.role, Accessible.Button);
        compare(button("Next").enabled, true);
        // The optional phase: color, production, history
        mouseClick(button("Next"));
        compare(dlg.phase, 2);
        verify(find(overlay(), i => i.Accessible.role === Accessible.Grouping && i.Accessible.name === "Color") !== undefined);
        verify(find(overlay(), i => i.text === "Production connection") !== undefined);
        verify(button("Test connection") === undefined, "the test button belongs to the second phase");
        compare(button("Next").enabled, false);
        compare(walker.problems(overlay()), []);
    }

    function test_theModalKeepsItsSizeInEveryPhase() {
        const dlg = openPicker();
        const w = dlg.width, h = dlg.height;
        compare(dlg.title, "Select database");
        dlg.pickEngine(dlg.catalog.find(c => c.key === "postgres"));
        compare(dlg.phase, 1);
        compare(dlg.title, "PostgreSQL");
        compare(dlg.width, w);
        compare(dlg.height, h);
        dlg.phase = 2;
        compare(dlg.title, "Optional");
        compare(dlg.width, w);
        compare(dlg.height, h);
        dlg.phase = 0;
        compare(dlg.height, h);
        dlg.close();
    }

    // The Excel/CSV card is SQLite underneath and only asks for a name.
    function test_excelCsvConnectionNeedsOnlyAName() {
        let dlg = openNew("sqlite");
        dlg.goTo(0);
        dlg.pickEngine(dlg.catalog.find(c => c.key === "datafiles"));
        compare(dlg.providerId, "sqlite");
        compare(dlg.phaseTitle, "Excel/CSV");
        verify(!dlg.testButton.visible);
        verify(!dlg.canFinish);
        dlg.profileName = "Budget 2026";
        verify(dlg.canFinish);
        const spy = createTemporaryObject(spyComp, testCase, {
            target: shell.connections,
            signalName: "connectionSaved"
        });
        dlg.trySave();
        tryCompare(spy, "count", 1);
        const id = spy.signalArguments[0][0];
        tryVerify(() => !dlg.visible);
        waitForTreeRoots();
        dlg.openFor(id, false);
        tryVerify(() => dlg.opened);
        compare(dlg.engineCard, "datafiles");
        tryVerify(() => dlg.valid);
        dlg.close();
        tryVerify(() => !dlg.visible);
        shell.connections.remove(id);
        tryVerify(() => model().indexOf(id) < 0);
    }

    function test_enginePickerFiltersSplitsMysqlAndMariadbAndClears() {
        const dlg = openPicker();
        const names = dlg.shownCatalog.map(c => c.name);
        verify(names.includes("SQLite"));
        verify(names.includes("PostgreSQL"));
        // MySQL and MariaDB are two cards of the same provider
        verify(names.includes("MySQL") || !dlg.connections.engines.some(e => e.id === "mysql"));
        if (dlg.connections.engines.some(e => e.id === "mysql")) {
            verify(names.includes("MariaDB"));
            compare(dlg.catalog.find(c => c.key === "mariadb").id, "mysql");
        }
        compare(dlg.cardGrid.columns, 4);
        keyClick(Qt.Key_P);
        keyClick(Qt.Key_O);
        verify(dlg.shownCatalog.length >= 1);
        verify(dlg.shownCatalog.every(c => c.name.toLowerCase().includes("po")));
        const clear = find(overlay(), i => i.accessibleName === "Clear search");
        verify(clear !== undefined);
        mouseClick(clear);
        compare(dlg.engineFilter, "");
        compare(dlg.shownCatalog.length, dlg.catalog.length);
        verify(find(overlay(), i => i.accessibleName === "Clear search") === undefined);
        dlg.close();
    }

    function test_nextWaitsForTheRequiredFieldsAndFinishWorksFromTheOptionalPhase() {
        const dlg = openNew();
        compare(dlg.nextButton.enabled, false);
        compare(dlg.saveButton.enabled, false);
        typeText("Wizard");
        field("Database file (or :memory:)").forceActiveFocus(Qt.TabFocusReason);
        typeText(newFile());
        compare(dlg.nextButton.enabled, true);
        compare(dlg.saveButton.enabled, true, "Finish is available once only the optional phase is left");
        mouseClick(dlg.nextButton);
        compare(dlg.phase, 2);
        compare(dlg.nextButton.enabled, false);
        compare(dlg.backButton.enabled, true);
        mouseClick(dlg.backButton);
        compare(dlg.phase, 1);
        compare(dlg.profileName, "Wizard");
        dlg.phase = 2;
        mouseClick(dlg.saveButton);
        tryVerify(() => !dlg.visible);
        tryCompare(model(), "count", 1);
    }

    function test_requiredFieldsAreValidatedInline() {
        const dlg = openNew();
        compare(dlg.saveButton.enabled, false);
        // Nothing is shouted at the user before they act
        verify(find(overlay(), i => i.text === "This field is required.") === undefined);
        typeText("Req");
        compare(dlg.saveButton.enabled, false);
        compare(dlg.invalidReason, "Fill in the required fields to save.");

        // Test connection with a missing field marks it, with text and icon, and says so
        dlg.testButton.forceActiveFocus(Qt.TabFocusReason);
        keyClick(Qt.Key_Return);
        const msg = find(overlay(), i => i.text === "This field is required.");
        verify(msg !== undefined);
        compare(shell.connections.testState, "idle");
        tryVerify(() => dlg.lastAnnouncement !== "");
        const file = field("Database file (or :memory:)");
        compare(file.Accessible.description, "Required. This field is required.");

        file.forceActiveFocus(Qt.TabFocusReason);
        typeText(newFile());
        verify(find(overlay(), i => i.text === "This field is required.") === undefined);
        compare(dlg.saveButton.enabled, true);

        // The name is required too
        dlg.nameField.forceActiveFocus(Qt.TabFocusReason);
        keyClick(Qt.Key_A, Qt.ControlModifier);
        keyClick(Qt.Key_Delete);
        keyClick(Qt.Key_Tab); // leaving the field shows the message
        verify(find(overlay(), i => i.text === "Enter a name for the connection.") !== undefined);
        compare(dlg.saveButton.enabled, false);
        compare(dlg.invalidReason, "Enter a name to save.");
    }

    function test_failedTestShowsMessageAndExpandableDetailsAndAnnounces() {
        const dlg = openNew();
        typeText("Broken");
        const file = field("Database file (or :memory:)");
        file.forceActiveFocus(Qt.TabFocusReason);
        const missing = testTempDir + "/missing-connection.db";
        typeText(missing);
        mouseClick(button("Advanced options"));
        const readOnly = find(overlay(), i => i.text === "Open read-only");
        readOnly.forceActiveFocus(Qt.TabFocusReason);
        keyClick(Qt.Key_Space);
        compare(readOnly.checked, true);

        dlg.testButton.forceActiveFocus(Qt.TabFocusReason);
        keyClick(Qt.Key_Return);
        // The busy state is an accessible item of its own (it may already be over by now).
        verify(walker.findAll(overlay(), i => i.Accessible.name === "Testing…").length > 0);
        tryCompare(shell.connections, "testState", "failed", 15000);

        const panel = dlg.testError;
        verify(panel.visible);
        compare(panel.title, "Could not connect");
        verify(panel.message !== "");
        verify(panel.detail.includes("missing-connection.db"), panel.detail);
        // plain message first; technical details start collapsed
        verify(!panel.detailsText.visible);
        compare(panel.detailsButton.Accessible.expandable, true);
        compare(panel.detailsButton.Accessible.expanded, false);
        tryVerify(() => dlg.lastAnnouncement.startsWith("Connection failed."));
        verify(dlg.lastAnnouncement.includes(panel.message));

        panel.detailsButton.forceActiveFocus(Qt.TabFocusReason);
        keyClick(Qt.Key_Space);
        verify(panel.detailsText.visible);
        compare(panel.detailsButton.Accessible.expanded, true);
        // selectable (and so copyable) text, reachable by Tab
        compare(panel.detailsText.readOnly, true);
        compare(panel.detailsText.selectByMouse, true);
        compare(panel.detailsText.Accessible.role, Accessible.EditableText);
        keyClick(Qt.Key_Tab);
        verify(panel.detailsText.activeFocus);
        panel.detailsText.selectAll();
        compare(panel.detailsText.selectedText, panel.detail);

        // Cancelling a dirty dialog asks before discarding; confirming drops the result.
        keyClick(Qt.Key_Escape);
        tryVerify(() => dlg.discardDialog.opened);
        mouseClick(dlg.discardDialog.confirmButton);
        tryVerify(() => !dlg.visible);
        compare(shell.connections.testState, "idle");
    }

    function test_cleanDialogClosesImmediatelyOnEscapeAndCancel() {
        // Phase 0: typing in the search filter does not mark the connection form dirty.
        const picker = openPicker();
        compare(picker.dirty, false);
        typeText("sqli");
        compare(picker.dirty, false);
        keyClick(Qt.Key_Escape);
        tryVerify(() => !picker.visible);
        compare(picker.discardDialog.visible, false);

        // Phase 1 after picking an engine with no edits: Cancel closes immediately.
        const dlg = openNew();
        compare(dlg.dirty, false);
        mouseClick(dlg.cancelButton);
        tryVerify(() => !dlg.visible);
        compare(dlg.discardDialog.visible, false);

        // Editing an existing connection without changes: Esc and Cancel close immediately.
        const id = addSqlite(newFile());
        shell.sidebar.selectId(id);
        shell.openConnectionDialog(id, false);
        tryVerify(() => shell.connectionDialog.opened);
        compare(shell.connectionDialog.dirty, false);
        keyClick(Qt.Key_Escape);
        tryVerify(() => !shell.connectionDialog.visible);
        compare(shell.connectionDialog.discardDialog.visible, false);

        shell.openConnectionDialog(id, false);
        tryVerify(() => shell.connectionDialog.opened);
        compare(shell.connectionDialog.dirty, false);
        mouseClick(shell.connectionDialog.cancelButton);
        tryVerify(() => !shell.connectionDialog.visible);
        compare(shell.connectionDialog.discardDialog.visible, false);
    }

    function test_dirtyDialogConfirmsDiscardOnEscapeAndCancel() {
        // New connection with edits: Esc and Cancel ask, Keep editing / Esc keeps edits, Discard closes.
        const dlg = openNew();
        compare(dlg.dirty, false);
        typeText("Unsaved");
        compare(dlg.dirty, true);

        keyClick(Qt.Key_Escape);
        tryVerify(() => dlg.discardDialog.opened);
        compare(dlg.discardDialog.title, "Discard unsaved changes?");
        tryVerify(() => focused() === dlg.discardDialog.cancelButton);
        compare(dlg.discardDialog.cancelButton.text, "Keep editing");
        compare(dlg.discardDialog.confirmButton.text, "Discard");
        compare(dlg.discardDialog.confirmButton.variant, "danger");
        compare(walker.problems(overlay()), []);

        // Pressing Esc in the confirmation keeps ConnectionDialog open with edits intact.
        keyClick(Qt.Key_Escape);
        tryVerify(() => !dlg.discardDialog.visible);
        verify(dlg.visible);
        compare(dlg.profileName, "Unsaved");

        // Clicking Cancel opens the same confirmation; Keep editing keeps edits intact.
        mouseClick(dlg.cancelButton);
        tryVerify(() => dlg.discardDialog.opened);
        mouseClick(dlg.discardDialog.cancelButton);
        tryVerify(() => !dlg.discardDialog.visible);
        verify(dlg.visible);
        compare(dlg.profileName, "Unsaved");

        // Confirming Discard closes ConnectionDialog and saves nothing.
        keyClick(Qt.Key_Escape);
        tryVerify(() => dlg.discardDialog.opened);
        keyClick(Qt.Key_Tab);
        compare(focused(), dlg.discardDialog.confirmButton);
        keyClick(Qt.Key_Return);
        tryVerify(() => !dlg.visible);
        compare(model().count, 0);

        // Existing connection opened from the tree: Discard preserves saved name and restores tree focus.
        const id = addSqlite(newFile());
        const originalName = model().get(0).name;
        shell.sidebar.selectId(id);
        shell.focusRegion(0);
        tryVerify(() => shell.sidebar.tree.activeFocus);
        shell.openConnectionDialog(id, false);
        tryVerify(() => dlg.opened);
        compare(dlg.dirty, false);
        dlg.nameField.forceActiveFocus(Qt.TabFocusReason);
        typeText("-edited");
        compare(dlg.dirty, true);
        keyClick(Qt.Key_Escape);
        tryVerify(() => dlg.discardDialog.opened);
        mouseClick(dlg.discardDialog.confirmButton);
        tryVerify(() => !dlg.visible);
        compare(model().get(0).name, originalName);
        tryVerify(() => shell.sidebar.tree.activeFocus, 5000, "focus must return to the tree after discarding");

        // Sub-forms and phase 2 controls also mark the dialog dirty.
        shell.openConnectionDialog(id, false);
        tryVerify(() => dlg.opened);
        compare(dlg.dirty, false);
        dlg.phase = 2;
        const prod = find(overlay(), i => i.text === "Production connection" && i.checked !== undefined);
        prod.forceActiveFocus(Qt.TabFocusReason);
        keyClick(Qt.Key_Space);
        compare(dlg.dirty, true);
        dlg.close();
        tryVerify(() => !dlg.visible);

        shell.openConnectionDialog(id, false);
        tryVerify(() => dlg.opened);
        compare(dlg.dirty, false);
        dlg.phase = 2;
        dlg.migrationForm.kindBox.activated(1);
        compare(dlg.migrationForm.dirty, true);
        compare(dlg.dirty, true);
        dlg.close();
        tryVerify(() => !dlg.visible);

        shell.openConnectionDialog(id, false);
        tryVerify(() => dlg.opened);
        compare(dlg.dirty, false);
        dlg.phase = 2;
        tabTo(aiBox(dlg.aiForm.enableBox));
        keyClick(Qt.Key_Space);
        compare(dlg.aiForm.dirty, true);
        compare(dlg.dirty, true);
        dlg.close();
        tryVerify(() => !dlg.visible);
    }

    function test_colorPickerByKeyboard() {
        const dlg = openNew();
        dlg.phase = 2;
        const picker = find(overlay(), i => i.Accessible.role === Accessible.Grouping && i.Accessible.name === "Color");
        verify(picker !== undefined);
        const swatches = walker.findAll(picker, i => i.Accessible.role === Accessible.RadioButton);
        compare(swatches.length, 10);
        compare(swatches.map(s => s.Accessible.name), ["No color", "Blue", "Orange", "Teal", "Purple", "Pink", "Gold", "Green", "Slate", "Red"]);
        compare(swatches.filter(s => s.Accessible.checked).length, 1);
        verify(swatches[0].Accessible.checked);
        // a single Tab stop for the whole group
        compare(swatches.filter(s => s.activeFocusOnTab).length, 1);
        for (const s of swatches)
            verify(s.width >= 24 && s.height >= 24);

        swatches[0].forceActiveFocus(Qt.TabFocusReason);
        keyClick(Qt.Key_Right);
        compare(dlg.colorIndex, 0);
        verify(swatches[1].Accessible.checked);
        verify(!swatches[0].Accessible.checked);
        verify(swatches[1].activeFocus);
        keyClick(Qt.Key_Down);
        compare(dlg.colorIndex, 1);
        keyClick(Qt.Key_End);
        compare(dlg.colorIndex, 8);
        keyClick(Qt.Key_Right); // stops at the last color
        compare(dlg.colorIndex, 8);
        keyClick(Qt.Key_Home);
        compare(dlg.colorIndex, -1);
        swatches[4].forceActiveFocus(Qt.TabFocusReason);
        keyClick(Qt.Key_Space);
        compare(dlg.colorIndex, 3);
        verify(find(picker, i => i.text === "Purple") !== undefined, "the name is also written out");
        compare(walker.problems(overlay()), []);
    }

    function test_passwordSectionOnlyWhenTheEngineHasASecretField() {
        const dlg = openNew();
        // SQLite has no secret field: no password controls at all
        verify(find(overlay(), i => i.accessibleName === "Password") === undefined);
        verify(find(overlay(), i => i.accessibleName === "Password storage") === undefined);
        compare(shell.connections.form.hasSecret, false);
        dlg.close();
    }

    function test_productionAndColorAreSavedFromTheDialog() {
        const dlg = openNew();
        typeText("Staging");
        field("Database file (or :memory:)").forceActiveFocus(Qt.TabFocusReason);
        typeText(newFile());
        dlg.phase = 2;
        const prod = find(overlay(), i => i.text === "Production connection");
        prod.forceActiveFocus(Qt.TabFocusReason);
        keyClick(Qt.Key_Space);
        compare(dlg.production, true);
        const picker = find(overlay(), i => i.Accessible.role === Accessible.Grouping && i.Accessible.name === "Color");
        const swatches = walker.findAll(picker, i => i.Accessible.role === Accessible.RadioButton);
        swatches[0].forceActiveFocus(Qt.TabFocusReason);
        keyClick(Qt.Key_Right);
        keyClick(Qt.Key_Right);
        compare(dlg.colorIndex, 1);
        dlg.saveButton.forceActiveFocus(Qt.TabFocusReason);
        keyClick(Qt.Key_Return);
        tryVerify(() => !dlg.visible);
        tryCompare(model(), "count", 1);
        compare(model().get(0).production, true);
        compare(model().get(0).colorIndex, 1);
        compare(model().get(0).colorName, "Orange");
        tryCompare(shell.sidebar, "currentProduction", true);
    }

    // H12: the migration settings of a connection's own database are in its dialog (saved with
    // database ""); a server connection without a database has none there, each database of the
    // tree has its own.
    function test_migrationsSectionOnlyWhenTheConnectionHasItsOwnDatabase() {
        const dlg = openNew();
        dlg.phase = 2; // the migrations are optional
        // The engine's form fills when its plugin has loaded (a pool thread).
        tryCompare(dlg, "migrationsShown", true, 5000, "SQLite: the file is the database");
        verify(find(overlay(), i => i.accessibleName === "Type of project") !== undefined);
        // What picking the engine card does
        dlg.providerId = "postgres";
        verify(shell.connections.selectEngine("postgres"), shell.connections.errorMessage);
        tryCompare(shell.connections.form, "databaseBlank", true);
        tryCompare(dlg, "migrationsShown", false, 5000, "a blank database: set from the tree");
        verify(find(overlay(), i => i.accessibleName === "Type of project") === undefined);
        verify(find(overlay(), i => i.text === "Project migrations") === undefined);
        // A fixed database brings it back.
        dlg.phase = 1;
        tryVerify(() => field("Database") !== undefined); // the Postgres form fills once its plugin loads
        field("Database").forceActiveFocus(Qt.TabFocusReason);
        typeText("shop");
        compare(shell.connections.form.databaseBlank, false);
        compare(dlg.migrationsShown, true);
        dlg.phase = 2;
        verify(find(overlay(), i => i.accessibleName === "Type of project") !== undefined);
        // Cleared again: hidden again.
        dlg.phase = 1;
        field("Database").forceActiveFocus(Qt.TabFocusReason);
        for (let i = 0; i < 4; ++i)
            keyClick(Qt.Key_Backspace);
        compare(dlg.migrationsShown, false);
        dlg.close();
    }

    function test_theConnectionDialogSavesTheOwnDatabaseWithoutDatabase() {
        const dlg = openNew();
        typeText("Project");
        field("Database file (or :memory:)").forceActiveFocus(Qt.TabFocusReason);
        typeText(newFile());
        dlg.migrationForm.kind = "laravel";
        dlg.migrationForm.folder = testMigrationsDir;
        dlg.migrationForm.checkFolder();
        tryCompare(shell.migrations, "folderState", "ok");
        const spy = createTemporaryObject(spyComp, testCase, {
            target: shell.connections,
            signalName: "connectionSaved"
        });
        dlg.saveButton.forceActiveFocus(Qt.TabFocusReason);
        keyClick(Qt.Key_Return);
        tryCompare(spy, "count", 1);
        const id = spy.signalArguments[0][0];
        tryVerify(() => !dlg.visible);
        verify(shell.migrations.isConfigured(id, ""));
        verify(shell.migrations.isConfiguredAny(id));
        compare(shell.migrations.settingsOf(id, "").kind, "laravel");
        verify(!shell.migrations.isConfigured(id, "shop"));
    }

    function test_migrationSettingsDialogKeepsOneProjectPerDatabase() {
        const id = addSqlite(newFile());
        const shop = {
            "valid": true,
            "connectionId": id,
            "database": "shop",
            "base": "shop"
        };
        const blog = {
            "valid": true,
            "connectionId": id,
            "database": "blog",
            "base": "blog"
        };
        shell.openMigrationSettings(shop);
        tryVerify(() => shell.migrationSettingsDialog?.opened);
        const dlg = shell.migrationSettingsDialog;
        compare(dlg.title, "Migrations of shop");
        tryVerify(() => dlg.form.kindBox.activeFocus);
        compare(dlg.form.kind, "");
        compare(walker.problems(overlay()), []);
        dlg.form.kind = "laravel";
        dlg.form.folder = testMigrationsDir;
        dlg.form.checkFolder();
        tryCompare(shell.migrations, "folderState", "ok");
        dlg.saveButton.forceActiveFocus(Qt.TabFocusReason);
        keyClick(Qt.Key_Return);
        tryVerify(() => !dlg.visible);
        verify(shell.migrations.isConfigured(id, "shop"));
        verify(!shell.migrations.isConfigured(id, ""));
        verify(!shell.migrations.isConfigured(id, "blog"));
        // The same dialog for the other database starts empty; the first one is still there.
        shell.openMigrationSettings(blog);
        tryVerify(() => dlg.opened);
        compare(dlg.title, "Migrations of blog");
        compare(dlg.form.kind, "");
        dlg.close();
        tryVerify(() => !dlg.visible);
        shell.openMigrationSettings(shop);
        tryVerify(() => dlg.opened);
        compare(dlg.form.kind, "laravel");
        compare(dlg.form.folder, shell.migrations.settingsOf(id, "shop").folder);
        // None removes the settings of this database only.
        dlg.form.kind = "";
        dlg.saveButton.forceActiveFocus(Qt.TabFocusReason);
        keyClick(Qt.Key_Return);
        tryVerify(() => !dlg.visible);
        verify(!shell.migrations.isConfigured(id, "shop"));
        verify(!shell.migrations.isConfiguredAny(id));
    }

    function test_migrationSettingsFolderErrorIsFlaggedAndDescribed() {
        const id = addSqlite(newFile());
        shell.openMigrationSettings({
            "valid": true,
            "connectionId": id,
            "database": "shop",
            "base": "shop"
        });
        tryVerify(() => shell.migrationSettingsDialog?.opened);
        const form = shell.migrationSettingsDialog.form;
        form.kind = "laravel";
        form.folder = "";
        verify(form.problem !== "");
        verify(form.statusLabel.isError);
        compare(form.statusLabel.Accessible.name, "Error: " + form.statusLabel.text);
        compare(form.folderField.Accessible.description, form.statusLabel.text);
        form.folder = testMigrationsDir;
        form.checkFolder();
        tryCompare(shell.migrations, "folderState", "ok");
        verify(!form.statusLabel.isError);
        compare(form.statusLabel.Accessible.name, form.statusLabel.text);
        compare(form.folderField.Accessible.description, "");
        // The worker's failure (valid input, folder that does not exist).
        form.folder = testMigrationsDir + "/does-not-exist";
        form.checkFolder();
        tryCompare(shell.migrations, "folderState", "failed");
        compare(form.problem, "");
        verify(form.statusLabel.isError);
        compare(form.statusLabel.Accessible.name, "Error: " + form.statusLabel.text);
        compare(form.folderField.Accessible.description, form.statusLabel.text);
        shell.migrationSettingsDialog.close();
        tryVerify(() => !shell.migrationSettingsDialog.visible);
    }

    function test_migrationsInTheContextMenuOpenTheSettingsOfThatNode() {
        const id = addSqlite(newFile());
        shell.focusRegion(0);
        keyClick(Qt.Key_F10, Qt.ShiftModifier);
        const menu = shell.sidebar.menu;
        tryVerify(() => menu.opened);
        menu.itemAt(4).triggered();
        menu.close();
        tryVerify(() => shell.migrationSettingsDialog?.opened);
        compare(shell.migrationSettingsDialog.connectionId, id);
        compare(shell.migrationSettingsDialog.database, "");
        shell.migrationSettingsDialog.close();
        tryVerify(() => !shell.migrationSettingsDialog.visible);
    }

    // ---- H13: the AI assistant section of the dialog -------------------------------------------

    function aiBox(box) {
        return box.check;
    }

    function test_aiSectionIsOffByDefaultAndShowsItsOptionsOnlyWhenOn() {
        const dlg = openNew();
        dlg.phase = 2; // the AI assistant is optional
        const form = dlg.aiForm;
        verify(dlg.aiShown);
        verify(find(overlay(), i => i.text === "AI assistant") !== undefined);
        compare(aiBox(form.enableBox).text, "Enable the AI assistant for this connection");
        compare(aiBox(form.enableBox).checked, false);
        compare(aiBox(form.enableBox).Accessible.role, Accessible.CheckBox);
        verify(aiBox(form.enableBox).Accessible.description !== "");
        // Nothing of the options while it is off; nothing was read from the database for a new one.
        verify(!form.schemasField.visible);
        verify(!form.maxField.visible);
        compare(walker.problems(overlay()), []);

        // By keyboard: Tab to the check box, Space.
        tabTo(aiBox(form.enableBox));
        keyClick(Qt.Key_Space);
        compare(form.enabled, true);
        tryVerify(() => form.schemasField.visible);
        compare(form.schemasField.Accessible.name, "Excluded schemas");
        compare(form.tablesField.Accessible.name, "Excluded tables");
        verify(form.schemasField.Accessible.description.indexOf("not even as the target of a foreign key") > 0);
        // The metadata options start off, each with the reason; masking starts on for text only.
        for (const [box, text] of [[form.commentsBox, "Send column and table comments"], [form.defaultsBox, "Send default values"], [form.checksBox, "Send CHECK constraints"], [form.enumBox, "Send the values of enum columns"], [form.definitionsBox, "Send view and routine definitions"]]) {
            compare(aiBox(box).text, text);
            compare(aiBox(box).checked, false, text);
            verify(aiBox(box).Accessible.description !== "", text);
        }
        compare(aiBox(form.literalsBox).text, "Mask text literals of the script before sending");
        compare(aiBox(form.literalsBox).checked, true);
        compare(aiBox(form.numbersBox).text, "Also mask numbers");
        compare(aiBox(form.numbersBox).checked, false);
        compare(form.maxField.text, "40");
        compare(form.maxField.Accessible.name, "Maximum tables sent");
        // Not a production connection: nothing to type.
        verify(!form.confirmField.visible);
        compare(walker.problems(overlay()), []);
        compare(walker.problems(shell), []);

        // A number outside 1..200 stops Save and says why.
        form.maxField.forceActiveFocus(Qt.TabFocusReason);
        keyClick(Qt.Key_A, Qt.ControlModifier);
        typeText("500");
        compare(form.maxTablesProblem, "Enter a number from 1 to 200.");
        verify(form.blocked);
        compare(dlg.holdReason !== "", true);
        compare(dlg.saveButton.enabled, false);
        dlg.close();
    }

    function test_aiOnAProductionConnectionNeedsTheNameTyped() {
        const id = addProduction("Shop", newFile());
        shell.sidebar.selectId(id);
        shell.openConnectionDialog(id, false);
        tryVerify(() => shell.connectionDialog.opened);
        const dlg = shell.connectionDialog;
        dlg.phase = 2;
        const form = dlg.aiForm;
        compare(dlg.production, true);
        compare(aiBox(form.enableBox).checked, false); // read from the database for an existing one
        tabTo(aiBox(form.enableBox));
        keyClick(Qt.Key_Space);
        tryVerify(() => form.confirmField.visible);
        compare(form.needsConfirmation, true);
        compare(form.confirmField.Accessible.name, "Connection name to confirm");
        verify(find(overlay(), i => i.text === "This is a production connection. Type its name (Shop) to turn the AI assistant on.") !== undefined);
        // Save waits, with the reason next to it and as its description.
        compare(dlg.saveButton.enabled, false);
        compare(dlg.holdReason, "Type the connection name to turn on the AI assistant for this production connection.");
        compare(dlg.saveButton.Accessible.description, dlg.holdReason);
        verify(find(overlay(), i => i.text === dlg.holdReason) !== undefined);
        compare(walker.problems(overlay()), []);
        // A wrong name is not enough; the right one is (the name is compared once trimmed).
        form.confirmField.forceActiveFocus(Qt.TabFocusReason);
        typeText("Sho");
        compare(dlg.saveButton.enabled, false);
        typeText("p");
        compare(form.confirmed, true);
        tryCompare(dlg.saveButton, "enabled", true);
        compare(dlg.holdReason, "");
        dlg.saveButton.forceActiveFocus(Qt.TabFocusReason);
        keyClick(Qt.Key_Return);
        tryVerify(() => !dlg.visible);
        tryVerify(() => shell.ai.isEnabled(id), 10000);
        // Opened again: it is on, and keeping it on asks for nothing.
        shell.openConnectionDialog(id, false);
        tryVerify(() => shell.connectionDialog.opened);
        tryCompare(aiBox(dlg.aiForm.enableBox), "checked", true);
        compare(dlg.aiForm.needsConfirmation, false);
        verify(!dlg.aiForm.confirmField.visible);
        dlg.close();
        tryVerify(() => !dlg.visible);
        // The controller does not rely on the dialog: no confirmation, no switch.
        verify(!shell.ai.saveSettings(addProduction("Other", newFile()), {
            "enabled": true
        }));
        verify(shell.ai.lastError.indexOf("production") >= 0);
    }

    function test_aiOnANewConnectionIsAskedWhenSavingAndStoredAfterCreatingIt() {
        const dlg = openNew();
        const form = dlg.aiForm;
        typeText("Fresh");
        field("Database file (or :memory:)").forceActiveFocus(Qt.TabFocusReason);
        typeText(newFile());
        dlg.phase = 2;
        tabTo(aiBox(form.enableBox));
        keyClick(Qt.Key_Space);
        form.excludedSchemas = "audit, internal";
        form.dirty = true;
        const prod = find(overlay(), i => i.text === "Production connection" && i.checked !== undefined);
        prod.forceActiveFocus(Qt.TabFocusReason);
        keyClick(Qt.Key_Space);
        tryCompare(dlg, "production", true);
        // Production and not yet typed: Save waits, even before the name matches anything.
        compare(dlg.saveButton.enabled, false);
        form.confirmField.forceActiveFocus(Qt.TabFocusReason);
        typeText("Fresh");
        tryCompare(dlg.saveButton, "enabled", true);
        const spy = createTemporaryObject(spyComp, testCase, {
            target: shell.connections,
            signalName: "connectionSaved"
        });
        dlg.saveButton.forceActiveFocus(Qt.TabFocusReason);
        keyClick(Qt.Key_Return);
        tryCompare(spy, "count", 1);
        const id = spy.signalArguments[0][0];
        tryVerify(() => !dlg.visible);
        tryVerify(() => shell.ai.isEnabled(id), 10000);
        compare(shell.ai.settingsOf(id).excludedSchemas, ["audit", "internal"]);
        // Defaults: only what was touched is stored; a new connection left alone stores nothing.
        compare(shell.ai.settingsOf(id).maskLiterals, true);
    }

    function test_aiSectionInSpanish() {
        const dlg = openNew();
        dlg.phase = 2; // the AI assistant is optional
        Language.choice = Language.Choice.Spanish;
        tryVerify(() => find(overlay(), i => i.text === "Activar el asistente de IA para esta conexión") !== undefined);
        compare(walker.problems(overlay()), []);
        tabTo(aiBox(dlg.aiForm.enableBox));
        keyClick(Qt.Key_Space);
        tryVerify(() => dlg.aiForm.schemasField.visible);
        compare(dlg.aiForm.schemasField.Accessible.name, "Esquemas excluidos");
        compare(dlg.aiForm.maxField.Accessible.name, "Máximo de tablas enviadas");
        compare(walker.problems(overlay()), []);
        dlg.close();
        Language.choice = Language.Choice.English;
    }

    function test_spanishNamesInTheList() {
        addProduction("Tienda", newFile());
        tryCompare(model(), "count", 1);
        shell.sidebar.selectId(model().get(0).connectionId);
        Language.choice = Language.Choice.Spanish;
        tryVerify(() => currentItem()?.Accessible.name === "Tienda, SQLite, Morado, producción");
        compare(walker.problems(shell.sidebar), []);
        verify(find(shell.sidebar, i => i.text === "PRODUCCIÓN") !== undefined);
        compare(CommandRegistry.find("connection.new").title, "Nueva conexión");
    }

    // The empty Test connection result used to share the dialog's height with the form (a nested
    // layout fills by default), leaving User and everything below it out of sight.
    function test_engineFieldsAreVisibleWithoutScrolling() {
        const picker = openPicker();
        const card = picker.catalog.find(c => c.key === "mysql");
        if (card === undefined)
            skip("the MySQL provider is not built");
        picker.pickEngine(card);
        tryCompare(picker, "phase", 1);
        const dlg = picker;
        const flick = dlg.flick;
        tryVerify(() => field("User") !== undefined && flick.height > 0);
        for (const name of ["Host", "Database", "User"]) {
            const t = field(name);
            const bottom = t.mapToItem(flick, 0, t.height).y;
            verify(bottom <= flick.height, name + " is cut off: bottom " + bottom + " of " + flick.height);
        }
    }

    // ---- connect by host or URL ----------------------------------------------------------------

    // The dialog on the settings of a server engine; the providers are not all in every build.
    function openServer(key) {
        const picker = openPicker();
        const card = picker.catalog.find(c => c.key === key);
        if (card === undefined) {
            picker.close();
            skip("the provider is not built: " + key);
        }
        picker.pickEngine(card);
        tryCompare(picker, "phase", 1);
        tryVerify(() => shell.connections.form.urlAvailable && field("Port") !== undefined);
        tryVerify(() => picker.nameField.activeFocus);
        return picker;
    }

    function test_portIsAtTheRightOfTheServerWithTheLabelsAbove_data() {
        return [
            {
                "tag": "mysql",
                "server": "Host"
            },
            {
                "tag": "mssql",
                "server": "Server"
            }
        ];
    }

    function test_portIsAtTheRightOfTheServerWithTheLabelsAbove(row) {
        const dlg = openServer(row.tag);
        const server = field(row.server), port = field("Port");
        const at = i => i.mapToItem(dlg.flick.contentItem, 0, 0);
        tryVerify(() => at(port).x >= at(server).x + server.width);
        compare(at(port).y, at(server).y);
        for (const [input, text] of [[server, row.server], [port, "Port"]]) {
            const label = find(input.parent.parent, i => i.text === text); // of its own delegate
            verify(label !== undefined, text);
            compare(at(label).x, at(input).x);
            verify(at(label).y + label.height <= at(input).y, text);
        }
        dlg.close();
    }

    function test_connectByUrlFromTheKeyboard() {
        const dlg = openServer("mysql");
        typeText("Shop");
        const form = shell.connections.form;
        // Host is the default: the URL is a preview, read-only
        compare(dlg.connectByBox.displayText, "Host");
        compare(dlg.connectByBox.Accessible.name, "Connect by");
        compare(dlg.urlField.readOnly, true);
        compare(dlg.urlField.text, "mysql://localhost:3306");
        field("Database").forceActiveFocus(Qt.TabFocusReason);
        typeText("app");
        compare(dlg.urlField.text, "mysql://localhost:3306/app");
        compare(walker.problems(overlay()), []);

        // Name, Connect by, URL: Down on the choice switches to URL
        dlg.nameField.forceActiveFocus(Qt.TabFocusReason);
        keyClick(Qt.Key_Tab);
        verify(dlg.connectByBox.activeFocus);
        keyClick(Qt.Key_Down);
        compare(form.byUrl, true);
        compare(dlg.connectByBox.displayText, "URL");
        compare(dlg.urlField.readOnly, false);
        compare(dlg.urlField.text, "mysql://localhost:3306/app");
        for (const name of ["Host", "Port", "Database"]) {
            compare(field(name).readOnly, true, name);
            verify(field(name).Accessible.description.includes("Set by the URL"), name);
        }
        compare(field("User").readOnly, false);

        // An invalid URL: said at the field, neither Test nor Finish go on
        keyClick(Qt.Key_Tab);
        verify(dlg.urlField.activeFocus);
        keyClick(Qt.Key_A, Qt.ControlModifier);
        typeText("mysql://db:x/app");
        compare(form.valid, false);
        compare(dlg.saveButton.enabled, false);
        compare(dlg.invalidReason, "Correct the connection URL to save.");
        const problem = "The port of the URL must be a number between 1 and 65535.";
        verify(find(overlay(), i => i.text === problem) === undefined, "not before leaving the field");
        dlg.runTest();
        compare(shell.connections.testState, "idle");
        compare(dlg.lastAnnouncement, problem);
        verify(find(overlay(), i => i.text === problem) !== undefined);
        verify(dlg.urlField.Accessible.description.includes(problem));
        compare(walker.problems(overlay()), []);

        // A pasted URL: the user and the password go to their fields
        const before = a11yProbe.clipboardText();
        a11yProbe.setClipboardText("mysql://ana:s%40cret@[::1]:3307/my%20shop?sslmode=require&charset=utf8");
        keyClick(Qt.Key_A, Qt.ControlModifier);
        keyClick(Qt.Key_V, Qt.ControlModifier);
        a11yProbe.setClipboardText(before);
        compare(dlg.urlField.text, "mysql://[::1]:3307/my%20shop?charset=utf8");
        compare(field("Host").text, "::1");
        compare(field("Port").text, "3307");
        compare(field("Database").text, "my shop");
        compare(field("User").text, "ana");
        compare(dlg.draft().password, "s@cret");
        compare(dlg.draft().passwordTouched, true);
        verify(find(overlay(), i => i.text === "Kept with the connection, but Quarry does not use these URL parameters: charset") !== undefined);
        compare(dlg.saveButton.enabled, true);
        compare(walker.problems(overlay()), []);

        // Back to Host: nothing is lost, and the fields are edited again
        dlg.connectByBox.forceActiveFocus(Qt.TabFocusReason);
        keyClick(Qt.Key_Up);
        compare(form.byUrl, false);
        compare(field("Host").text, "::1");
        compare(field("Host").readOnly, false);
        compare(dlg.urlField.text, "mysql://[::1]:3307/my%20shop?charset=utf8");
        dlg.close();
        tryVerify(() => !dlg.visible);
        compare(dlg.password, "");
    }

    function test_theUrlModeIsSavedAndComesBack() {
        const dlg = openServer("mysql");
        typeText("By URL");
        shell.connections.form.byUrl = true;
        dlg.passwordMode = 2; // never the keychain
        dlg.urlField.forceActiveFocus(Qt.TabFocusReason);
        keyClick(Qt.Key_A, Qt.ControlModifier);
        typeText("mysql://ana:pw@db/shop");
        keyClick(Qt.Key_Return); // finishes without leaving the field
        tryVerify(() => !dlg.visible);
        tryCompare(model(), "count", 1);
        const id = model().get(0).connectionId;
        shell.openConnectionDialog(id, false);
        tryVerify(() => dlg.opened);
        compare(shell.connections.form.byUrl, true);
        compare(dlg.urlField.text, "mysql://db:3306/shop");
        compare(field("User").text, "ana");
        compare(dlg.dirty, false);
        dlg.close();
    }

    function test_sqliteHasNoConnectBy() {
        const dlg = openNew();
        tryVerify(() => field("Database file (or :memory:)") !== undefined);
        compare(dlg.connectByBox.visible, false);
        compare(dlg.urlField.visible, false);
        dlg.close();
    }

    // The smallest window (Main.qml) at 200%: every control is reached with Tab and seen whole.
    function test_theModalWorksInTheSmallestWindowAt200Percent_data() {
        return [
            {
                "tag": "English",
                "language": Language.Choice.English,
                "connectBy": "Connect by"
            },
            {
                "tag": "Spanish",
                "language": Language.Choice.Spanish,
                "connectBy": "Conectar por"
            }
        ];
    }

    function test_theModalWorksInTheSmallestWindowAt200Percent(row) {
        Theme.zoom = 2.0;
        Language.choice = row.language;
        const holder = overlay();
        const win = testCase.Window.window;
        const before = Qt.size(win.width, win.height);
        win.width = 640;
        win.height = 400;
        try {
            tryCompare(holder, "width", 640);
            tryCompare(holder, "height", 400);
            const picker = openPicker();
            verify(picker.cardGrid.height >= picker.cardGrid.cellHeight);
            picker.close();
            tryVerify(() => !picker.visible);
            const dlg = openServer("mysql");
            compare(dlg.connectByBox.Accessible.name, row.connectBy);
            shell.connections.form.byUrl = true;
            dlg.profileName = "Small";
            const seen = [];
            dlg.nameField.forceActiveFocus(Qt.TabFocusReason);
            for (let i = 0; i < 40; ++i) {
                const item = focused();
                if (seen.includes(item))
                    break;
                seen.push(item);
                const name = item.Accessible.name || item.text;
                const inside = area => {
                    const p = item.mapToItem(area, 0, 0);
                    return p.x >= 0 && p.x + item.width <= area.width + 1 && p.y >= -1 && p.y + item.height <= area.height + 1;
                };
                // The error of the field just left can push this one down: let the layout settle.
                waitForRendering(dlg.pager, 50);
                tryVerify(() => inside(dlg.pager), 5000, name + " is out of the dialog");
                if (walker.findAll(dlg.flick.contentItem, i => i === item).length > 0)
                    tryVerify(() => inside(dlg.flick), 5000, name + " is out of the form");
                keyClick(Qt.Key_Tab);
            }
            for (const item of [dlg.connectByBox, dlg.urlField, dlg.testButton, dlg.cancelButton])
                verify(seen.includes(item), "Tab never reached " + item);
            compare(walker.problems(overlay()), []);
            dlg.close();
            tryVerify(() => !dlg.visible);
        } finally {
            Theme.zoom = 1.0;
            Language.choice = Language.Choice.English;
            win.width = before.width;
            win.height = before.height;
        }
    }

    // ---- folders of connections --------------------------------------------------------------

    function addFolder(name) {
        const spy = createTemporaryObject(spyComp, testCase, {
            target: shell.connections,
            signalName: "folderSaved"
        });
        shell.connections.saveFolder("", name);
        tryCompare(spy, "count", 1);
        return spy.signalArguments[0][0];
    }

    function folderOf(id) {
        return model().get(model().indexOf(id)).folderId;
    }

    // The names of the rows of the tree, top to bottom, as the view shows them.
    function rowNames() {
        const tree = shell.sidebar.tree;
        tree.forceLayout();
        const out = [];
        for (let r = 0; r < tree.rows; ++r)
            out.push(tree.roleAt(r, SchemaTreeModel.NameRole));
        return out;
    }

    // Like tryCompare(), which only takes properties: a failure shows the rows there were.
    function waitForRows(expected) {
        for (let i = 0; i < 100 && rowNames().join() !== expected; ++i)
            wait(50);
        compare(rowNames().join(), expected);
    }

    function rowItem(name) {
        const tree = shell.sidebar.tree;
        const row = rowNames().indexOf(name);
        verify(row >= 0, name + " is not in the tree");
        tryVerify(() => tree.itemAtIndex(tree.index(row, 0)) !== null);
        return tree.itemAtIndex(tree.index(row, 0));
    }

    function test_foldersByKeyboard() {
        const id = addProduction("Shop", newFile());
        const tools = () => shell.sidebar.folderDialogs;
        const tree = shell.sidebar.tree;
        shell.sidebar.selectId(id);

        // Create: the button of the header
        shell.sidebar.newFolderButton.forceActiveFocus(Qt.TabFocusReason);
        keyClick(Qt.Key_Space);
        tryVerify(() => tools()?.nameDialog.opened);
        compare(walker.problems(overlay()), []);
        compare(tools().nameDialog.confirmButton.enabled, false);
        typeText("Work");
        keyClick(Qt.Key_Return);
        tryVerify(() => !tools().nameDialog.visible);
        tryVerify(() => rowNames().join() === "Work,Shop");
        tryVerify(() => currentItem()?.name === "Work");
        compare(shell.sidebar.lastAnnouncement, "Folder “Work” created");
        compare(currentItem().Accessible.role, Accessible.TreeItem);
        compare(currentItem().Accessible.description, "Folder, 0 item(s), level 1, 1 of 2");
        compare(walker.problems(shell.sidebar), []);
        // A folder is not a connection: none of their commands acts on it
        for (const command of ["connection.edit", "connection.duplicate", "connection.delete"])
            compare(CommandRegistry.find(command).enabled, false, command);

        // A repeated name is refused, and says why
        shell.sidebar.folderTools().askNew();
        tryVerify(() => tools().nameDialog.opened);
        typeText("work");
        compare(tools().nameDialog.confirmButton.enabled, false);
        compare(tools().nameDialog.field.Accessible.description, "There is already a folder with that name.");
        keyClick(Qt.Key_Escape);
        tryVerify(() => !tools().nameDialog.visible);

        // Move the connection: Shift+F10, "Move to folder…", the folder, Enter
        shell.sidebar.selectId(id);
        shell.focusRegion(0);
        keyClick(Qt.Key_F10, Qt.ShiftModifier);
        const menu = shell.sidebar.menu;
        tryVerify(() => menu.opened);
        for (let i = 0; i < menu.count && menu.itemAt(menu.currentIndex)?.text !== "Move to folder…"; ++i)
            keyClick(Qt.Key_Down);
        compare(menu.itemAt(menu.currentIndex).text, "Move to folder…");
        keyClick(Qt.Key_Return);
        tryVerify(() => tools().moveDialog.opened);
        compare(walker.problems(overlay()), []);
        keyClick(Qt.Key_Down);
        keyClick(Qt.Key_Return);
        tryVerify(() => folderOf(id) !== "");
        tryVerify(() => currentItem()?.name === "Shop");
        compare(currentItem().depth, 1);
        verify(currentItem().Accessible.description.includes("level 2, 1 of 1"));
        compare(shell.sidebar.lastAnnouncement, "“Shop” moved to folder Work");
        tryVerify(() => tree.activeFocus);

        // Left goes to the folder, and folds it; Right opens it
        keyClick(Qt.Key_Left);
        compare(currentItem().name, "Work");
        keyClick(Qt.Key_Left);
        tryVerify(() => rowNames().join() === "Work");
        compare(currentItem().Accessible.expanded, false);
        keyClick(Qt.Key_Right);
        tryVerify(() => rowNames().join() === "Work,Shop");

        // Rename: F2
        keyClick(Qt.Key_F2);
        tryVerify(() => tools().nameDialog.opened);
        compare(tools().nameDialog.field.text, "Work");
        keyClick(Qt.Key_A, Qt.ControlModifier);
        typeText("Clients");
        keyClick(Qt.Key_Return);
        tryVerify(() => rowNames().join() === "Clients,Shop");
        tryVerify(() => tree.activeFocus);

        // Its menu, then Delete: the connection stays
        keyClick(Qt.Key_F10, Qt.ShiftModifier);
        tryVerify(() => tools().menu.opened);
        compare([0, 1, 2, 3].map(i => tools().menu.itemAt(i).text), ["Expand or collapse", "New folder…", "Rename folder…", "Delete folder…"]);
        compare(walker.problems(overlay()), []);
        keyClick(Qt.Key_Escape);
        tryVerify(() => !tools().menu.visible);
        tryVerify(() => tree.activeFocus);
        keyClick(Qt.Key_Delete);
        tryVerify(() => tools().confirmDialog.opened);
        compare(walker.problems(overlay()), []);
        tabTo(button("Delete folder"));
        keyClick(Qt.Key_Return);
        tryVerify(() => model().folders.length === 0);
        tryVerify(() => rowNames().join() === "Shop");
        compare(folderOf(id), "");
        compare(model().count, 1);
        tryVerify(() => shell.regionOf(focused()) >= 0);
    }

    function test_foldedFoldersStayFoldedAndSearchLooksInside() {
        const id = addProduction("Shop", newFile());
        addProduction("Blog", newFile());
        const folder = addFolder("Work");
        shell.connections.moveToFolder(id, folder);
        tryVerify(() => rowNames().join() === "Work,Shop,Blog");
        tryVerify(() => currentItem()?.name === "Shop");
        const tree = shell.sidebar.tree;
        tree.goTo(0);
        tree.collapseRow(0);
        const collapsed = () => tree.roleAt(rowNames().indexOf("Work"), SchemaTreeModel.FolderCollapsedRole);
        tryVerify(collapsed);

        // Another connection arriving does not open it; loading everything again does not either
        addProduction("Zeta", newFile());
        tryVerify(() => rowNames().join() === "Work,Blog,Zeta");
        model().start();
        tryVerify(() => !model().loading);
        wait(50);
        compare(rowNames().join(), "Work,Blog,Zeta");

        // The search shows what is inside, and clearing it folds the folder again
        // (searching everything, the other connections stay in sight)
        shell.sidebar.filterField.text = "shop";
        waitForRows("Work,Shop,Blog,Zeta");
        shell.sidebar.filterField.text = "";
        tryVerify(() => rowNames().join() === "Work,Blog,Zeta");
        verify(collapsed());

        // Left open, it opens by itself when the tree is made again
        tree.expandRow(0);
        tryVerify(() => !collapsed());
        model().start();
        tryVerify(() => !model().loading);
        tryVerify(() => rowNames().join() === "Work,Shop,Blog,Zeta");

        // Selecting a connection of a folded folder opens it
        tree.collapseRow(0);
        tryVerify(collapsed);
        shell.sidebar.selectId(id);
        compare(shell.sidebar.currentName, "Shop");
        compare(rowNames().join(), "Work,Shop,Blog,Zeta");
    }

    // Drags one row to a point of the tree, checking what the label says before the drop.
    function dragRow(name, x, y, label) {
        const tree = shell.sidebar.tree;
        const item = rowItem(name);
        const from = item.mapToItem(tree, item.width / 2, item.height / 2);
        mousePress(tree, from.x, from.y);
        for (let step = 1; step <= 5; ++step)
            mouseMove(tree, from.x + (x - from.x) * step / 5, from.y + (y - from.y) * step / 5, 20, Qt.LeftButton);
        compare(shell.sidebar.dragId !== "", label !== "");
        if (label !== "") {
            const box = walker.findAll(tree, i => i.objectName === "dragLabel")[0];
            verify(box.visible);
            verify(walker.findAll(box, i => i.text === label).length === 1, "the label does not say " + label);
        }
    }

    function test_dragToAFolderAndOut() {
        const id = addProduction("Shop", newFile());
        const folder = addFolder("Work");
        tryVerify(() => rowNames().join() === "Work,Shop");
        const tree = shell.sidebar.tree;
        const middle = name => {
            const item = rowItem(name);
            return item.mapToItem(tree, item.width / 2, item.height / 2);
        };

        // Esc cancels
        let to = middle("Work");
        dragRow("Shop", to.x, to.y, "Move to Work");
        keyClick(Qt.Key_Escape);
        compare(shell.sidebar.dragId, "");
        mouseRelease(tree, to.x, to.y);
        wait(50);
        compare(folderOf(id), "");

        dragRow("Shop", to.x, to.y, "Move to Work");
        compare(shell.sidebar.dropFolder, folder);
        mouseRelease(tree, to.x, to.y);
        tryVerify(() => folderOf(id) === folder);
        tryVerify(() => rowNames().join() === "Work,Shop");
        tryVerify(() => currentItem()?.name === "Shop" && currentItem().depth === 1);

        // A folder is not dragged
        dragRow("Work", 20, tree.height - 10, "");
        mouseRelease(tree, 20, tree.height - 10);

        // The empty space below is the top level
        dragRow("Shop", tree.width / 2, tree.height - 10, "Move to the top level");
        mouseRelease(tree, tree.width / 2, tree.height - 10);
        tryVerify(() => folderOf(id) === "");
        tryVerify(() => currentItem()?.name === "Shop" && currentItem().depth === 0);
    }

    function test_anOpenConnectionStaysOpenWhenMoved() {
        const id = addProduction("Shop", newFile());
        const folder = addFolder("Work");
        const tree = shell.sidebar.tree;
        tryVerify(() => rowNames().join() === "Work,Shop");
        tree.expandRow(1);
        tryVerify(() => rowNames().includes("Triggers"), 20000);
        const inside = rowNames().slice(2).join();
        shell.connections.moveToFolder(id, folder);
        tryVerify(() => folderOf(id) === folder);
        waitForRows("Work,Shop," + inside);
        verify(tree.isExpanded(1));
        shell.connections.removeFolder(folder);
        waitForRows("Shop," + inside);
        verify(tree.isExpanded(0));
    }

    function test_anOpenConnectionStaysOpenAfterASearch() {
        const id = addProduction("Shop", newFile());
        const folder = addFolder("Work");
        const tree = shell.sidebar.tree;
        tryVerify(() => rowNames().join() === "Work,Shop");
        tree.expandRow(1);
        tryVerify(() => rowNames().includes("Triggers"), 20000);
        const inside = rowNames().slice(2).join();
        const changes = [
            {
                "change": () => shell.connections.moveToFolder(id, folder),
                "rows": "Work,Shop," + inside
            },
            {
                "change": () => shell.connections.removeFolder(folder),
                "rows": "Shop," + inside
            }
        ];
        for (const c of changes) {
            shell.sidebar.filterField.text = "shop";
            tryVerify(() => shell.connections.tree.filterActive);
            wait(50);
            c.change();
            wait(200);
            shell.sidebar.filterField.text = "";
            waitForRows(c.rows);
        }
    }

    function test_draggingARowThatCannotMoveScrolls() {
        // Enough rows for the tree to scroll.
        for (let i = 10; i < 30; ++i)
            addProduction("C" + i, newFile());
        tryCompare(model(), "count", 20);
        const tree = shell.sidebar.tree;
        const drag = name => {
            tree.positionViewAtRow(0, TableView.AlignTop);
            tree.forceLayout();
            const item = rowItem(name);
            const from = item.mapToItem(tree, item.width / 2, item.height / 2);
            mousePress(tree, from.x, from.y);
            for (let step = 1; step <= 5; ++step)
                mouseMove(tree, from.x, from.y - step * 20, 20, Qt.LeftButton);
            compare(shell.sidebar.dragId, "", name);
            // The view has the drag, so it is scrolling. Not contentY: it also moves as the view
            // re-estimates the height of its rows.
            verify(tree.dragging, "dragging " + name + " did not scroll");
            mouseRelease(tree, from.x, from.y - 100);
            tree.cancelFlick();
        };
        tree.forceLayout();
        verify(tree.contentHeight > tree.height + 100);
        drag("C11"); // there is no folder to move it to
        for (const name of ["F1", "F2", "F3", "F4"])
            addFolder(name);
        tryVerify(() => rowNames()[3] === "F4");
        drag("F4"); // low enough for the pointer to stay in the tree
        tree.expandRow(4); // C10
        tryVerify(() => rowNames().includes("Triggers"), 20000);
        drag("Triggers");
    }

    function test_theDialogChoosesTheFolder() {
        const work = addFolder("Work");
        const home = addFolder("Home");
        const file = newFile();
        const dlg = openNew("sqlite");
        dlg.profileName = "Shop";
        shell.connections.form.setValue(0, file);
        dlg.goTo(2);
        tryCompare(dlg, "phase", 2);
        tryVerify(() => dlg.folderBox.visible);
        compare(walker.problems(overlay()), []);
        compare(dlg.folderBox.Accessible.name, "Folder");
        compare(dlg.folderBox.displayText, "No folder");
        tabTo(dlg.folderBox);
        keyClick(Qt.Key_Down); // Home, Work
        keyClick(Qt.Key_Down);
        compare(dlg.folderBox.displayText, "Work");
        compare(dlg.dirty, true);
        dlg.saveButton.clicked();
        tryVerify(() => !dlg.visible);
        tryCompare(model(), "count", 1);
        const id = model().get(0).connectionId;
        compare(folderOf(id), work);
        tryCompare(shell.sidebar, "currentId", id);

        // Editing shows the folder it is in, and keeps it unless another is chosen
        shell.openConnectionDialog(id, false);
        tryVerify(() => dlg.opened);
        compare(dlg.folderBox.displayText, "Work");
        dlg.folderBox.activated(1);
        dlg.saveButton.clicked();
        tryVerify(() => folderOf(id) === home);
        // Renaming in the dialog leaves it where it is
        tryVerify(() => !dlg.visible);
        shell.openConnectionDialog(id, false);
        tryVerify(() => dlg.opened);
        dlg.profileName = "Store";
        dlg.edited();
        dlg.saveButton.clicked();
        tryVerify(() => names().join() === "Store");
        compare(folderOf(id), home);
    }

    function test_foldersAt200PercentInSpanish() {
        const id = addProduction("A connection with a rather long name", newFile());
        const folder = addFolder("Un nombre de carpeta bastante largo para el panel");
        shell.connections.moveToFolder(id, folder);
        tryVerify(() => currentItem()?.depth === 1);
        Theme.zoom = 2.0;
        Language.choice = Language.Choice.Spanish;
        const win = testCase.Window.window;
        const before = Qt.size(win.width, win.height);
        win.width = 640;
        win.height = 400;
        try {
            tryCompare(overlay(), "width", 640);
            compare(shell.sidebar.newFolderButton.accessibleName, "Nueva carpeta");
            const tools = shell.sidebar.folderTools();
            tools.askNew();
            tryVerify(() => tools.nameDialog.opened);
            for (const item of [tools.nameDialog.field, tools.nameDialog.confirmButton]) {
                const p = item.mapToItem(overlay(), 0, 0);
                verify(p.x >= 0 && p.y >= 0 && p.x + item.width <= 640 && p.y + item.height <= 400, item + " is off the window");
            }
            tools.nameDialog.close();
            tryVerify(() => !tools.nameDialog.visible);
            tools.askMove(id);
            tryVerify(() => tools.moveDialog.opened);
            compare(walker.problems(overlay()), []);
            tools.moveDialog.close();
            tryVerify(() => !tools.moveDialog.visible);
            tools.askDelete(folder);
            tryVerify(() => tools.confirmDialog.opened);
            verify(find(overlay(), i => i.text !== undefined && String(i.text).startsWith("¿Eliminar la carpeta")) !== undefined);
            tools.confirmDialog.close();
            tryVerify(() => !tools.confirmDialog.visible);
            // The names wrap inside the panel instead of being cut
            const tree = shell.sidebar.tree;
            tree.goTo(0);
            tryVerify(() => currentItem() !== null && Math.abs(currentItem().height - currentItem().implicitHeight) <= 1);
            verify(currentItem().width <= tree.width);
        } finally {
            Theme.zoom = 1.0;
            Language.choice = Language.Choice.English;
            win.width = before.width;
            win.height = before.height;
        }
    }

    function test_importConnectionsListsWhatItFindsAndSavesTheChosen() {
        // Never the real DBeaver workspace of whoever runs the tests.
        a11yProbe.setEnvironment("APPDATA", testTempDir);
        CommandRegistry.trigger("connection.import");
        tryVerify(() => shell.importDialog?.opened);
        const dialog = shell.importDialog;
        tryVerify(() => !dialog.importer.busy && dialog.importer.errorMessage !== "");
        verify(!dialog.importButton.enabled);

        dialog.read(shell.connections.toLocalPath(Qt.resolvedUrl("fixtures/data-sources.json")));
        tryCompare(dialog.list, "count", 2);
        compare(dialog.tickedCount, 1); // the unsupported one is not
        compare(walker.problems(overlay()), []);
        dialog.importButton.clicked();
        tryCompare(model(), "count", 1);
        verify(dialog.outcome !== "");
        dialog.close();
        tryVerify(() => !dialog.visible);
    }
}
