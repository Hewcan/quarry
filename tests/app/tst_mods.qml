import QtQuick
import QtTest
import Quarry.Controls

// The mods console and the permission dialog (H23 phase C): opened from the palette command,
// the list of mods with its state in words, the question before a mod runs (Cancel first, the
// warnings as words), the log, and everything by keyboard. The mod is a temporary folder in
// $QUARRY_CONFIG_DIR (the test executable points it at one); nothing of it runs before the user
// activates it.
TestCase {
    id: testCase

    property var shell: null
    readonly property string modId: "acme.demo"
    readonly property string manifest: JSON.stringify({
        "id": "acme.demo",
        "name": "Demo Mod",
        "version": "1.2.0",
        "description": "Says hello.",
        "permissions": ["ui.command", "results.read"]
    })
    readonly property string script: "quarry.log('info', 'demo activated');\n" + "quarry.log('error', 'something odd');\n" + "quarry.registerCommand('hello', 'Say hello', function () {});\n"

    name: "Mods"
    when: windowShown
    width: 900
    height: 800
    visible: true

    A11y {
        id: walker
    }

    // ---- helpers -----------------------------------------------------------------------------

    function find(root, pred) {
        return walker.findAll(root, i => i.visible && pred(i))[0];
    }

    function textItem(root, str) {
        return find(root, i => i.text === str);
    }

    function openConsole() {
        CommandRegistry.trigger("mods.openConsole");
        tryVerify(() => shell.modConsoleDialog !== null && shell.modConsoleDialog.opened);
        return shell.modConsoleDialog;
    }

    function closeAll() {
        for (const d of [shell.modPermissionDialog, shell.modConsoleDialog]) {
            if (d && d.visible) {
                tryVerify(() => d.opened || !d.visible);
                d.close();
                tryVerify(() => !d.visible);
            }
        }
    }

    function actionButton(consoleDialog) {
        return find(consoleDialog.contentItem, i => i.Accessible.name === "Activate Demo Mod" || i.Accessible.name === "Deactivate Demo Mod");
    }

    function initTestCase() {
        a11yProbe.writeMod(testConfigDir, modId, manifest, script);
        const comp = Qt.createComponent(Qt.resolvedUrl("../../src/app/qml/MainWindow.qml"));
        compare(comp.status, Component.Ready, comp.errorString());
        shell = comp.createObject(testCase, {
            width: testCase.width,
            height: testCase.height,
            databasePath: testTempDir + "/mods.db",
            providerDirectory: testPluginDir
        });
        verify(shell !== null);
        // Nothing of it before the first frame; then the manifests are read, and nothing runs.
        tryVerify(() => shell.mods.started);
        compare(shell.modConsoleDialog, null);
        compare(shell.modPermissionDialog, null);
    }

    function init() {
        closeAll();
        Theme.mode = Theme.Mode.System;
        Theme.resetZoom();
        shell.resetLayout();
        shell.focusRegion(1);
    }

    function cleanupTestCase() {
        shell.mods.deactivate(modId);
    }

    // ---- the command and the console ---------------------------------------------------------

    function test_1_commandIsInThePalette() {
        const c = CommandRegistry.find("mods.openConsole");
        verify(c !== null && c !== undefined);
        compare(c.category, "Mods");
        compare(c.title, "Open console");
    }

    function test_2_theConsoleListsTheModWithItsStateInWords() {
        const d = openConsole();
        compare(d.title, "Mods");
        compare(d.Accessible.role, Accessible.Dialog);
        const text = walker.findAll(d.contentItem, i => i.visible && typeof i.text === "string").map(i => i.text);
        verify(text.some(t => t.includes("Demo Mod") && t.includes("1.2.0") && t.includes("Inactive")), text);
        verify(text.includes(modId));
        verify(text.includes("Says hello."));
        const b = actionButton(d);
        verify(b !== undefined);
        compare(b.text, "Activate");
        compare(b.Accessible.role, Accessible.Button);
        // The keyboard starts on the first mod's button.
        tryVerify(() => b.activeFocus);
        compare(walker.problems(d.contentItem), []);
        // Nothing runs by itself.
        compare(CommandRegistry.find("mod." + modId + ".hello"), null);
    }

    function test_3_activatingAsksFirstAndCancelIsTheSafeAnswer() {
        const d = openConsole();
        const b = actionButton(d);
        tryVerify(() => b.activeFocus);
        keyClick(Qt.Key_Space);
        tryVerify(() => shell.modPermissionDialog !== null && shell.modPermissionDialog.opened);
        const p = shell.modPermissionDialog;
        compare(p.title, "Activate “Demo Mod”?");
        compare(walker.dialogProblems(p), []);
        // The focus starts on Cancel.
        tryVerify(() => p.cancelButton.activeFocus);
        compare(p.cancelButton.text, "Cancel");
        compare(p.allowButton.text, "Allow and activate");
        // What it asks for, in words; the one that reads data says so in text too.
        const texts = walker.findAll(p.contentItem, i => i.visible && typeof i.text === "string").map(i => i.text);
        verify(texts.includes("Can read your data"), texts);
        compare(walker.problems(p.contentItem), []);
        // Esc is "no": the mod stays off.
        keyClick(Qt.Key_Escape);
        tryVerify(() => !p.visible);
        compare(CommandRegistry.find("mod." + modId + ".hello"), null);
        compare(actionButton(d).text, "Activate");
        // The focus is back where it was.
        tryVerify(() => actionButton(d).activeFocus);
    }

    function test_4_allowingActivatesTheModAndShowsItsLog() {
        const d = openConsole();
        const b = actionButton(d);
        tryVerify(() => b.activeFocus);
        keyClick(Qt.Key_Return);
        tryVerify(() => shell.modPermissionDialog !== null && shell.modPermissionDialog.opened);
        const p = shell.modPermissionDialog;
        tryVerify(() => p.cancelButton.activeFocus);
        keyClick(Qt.Key_Tab); // Cancel -> Allow
        verify(p.allowButton.activeFocus);
        keyClick(Qt.Key_Space);
        tryVerify(() => !p.visible);

        tryCompare(actionButton(d), "text", "Deactivate");
        const c = CommandRegistry.find("mod." + modId + ".hello");
        verify(c !== null && c !== undefined);
        compare(c.category, "Demo Mod");
        compare(c.title, "Say hello");
        // The log shows what it wrote, with the level in words.
        const view = d.logView;
        tryVerify(() => view.lines.count >= 2);
        const lines = walker.findAll(view.lines.contentItem, i => i.visible && i.Accessible.role === Accessible.ListItem).map(i => i.Accessible.name);
        verify(lines.some(l => l.includes("demo activated") && l.includes("[Info]")), lines);
        verify(lines.some(l => l.includes("something odd") && l.includes("[Error]")), lines);
        compare(walker.problems(d.contentItem), []);
    }

    function test_5_filtersClearAndCopy() {
        const d = openConsole();
        const log = shell.mods.log;
        tryVerify(() => log.count >= 2);
        const all = log.count;
        // Only errors.
        d.levelFilterBox.currentIndex = 2;
        d.levelFilterBox.activated(2);
        compare(log.minLevel, 2);
        verify(log.count < all && log.count >= 1);
        d.levelFilterBox.currentIndex = 0;
        d.levelFilterBox.activated(0);
        compare(log.count, all);
        // One mod.
        d.modFilterBox.currentIndex = 1;
        d.modFilterBox.activated(1);
        compare(log.modFilter, modId);
        compare(log.count, all);

        // Copy puts the lines shown on the clipboard.
        const saved = a11yProbe.clipboardText();
        a11yProbe.setClipboardText("");
        d.copyButton.forceActiveFocus(Qt.TabFocusReason);
        keyClick(Qt.Key_Space);
        verify(a11yProbe.clipboardText().includes("demo activated"));
        a11yProbe.setClipboardText(saved);

        // Clear empties the log of the mod chosen, and the focus stays in the filters.
        d.clearButton.forceActiveFocus(Qt.TabFocusReason);
        keyClick(Qt.Key_Space);
        compare(log.count, 0);
        verify(d.logView.visible);
        compare(d.clearButton.enabled, false);
        tryVerify(() => d.modFilterBox.activeFocus);
    }

    function test_6_deactivatingRemovesTheCommand() {
        const d = openConsole();
        const b = actionButton(d);
        compare(b.text, "Deactivate");
        b.forceActiveFocus(Qt.TabFocusReason);
        keyClick(Qt.Key_Space);
        tryCompare(actionButton(d), "text", "Activate");
        compare(CommandRegistry.find("mod." + modId + ".hello"), null);
        const text = walker.findAll(d.contentItem, i => i.visible && typeof i.text === "string").map(i => i.text);
        verify(text.some(t => t.includes("Demo Mod") && t.includes("Inactive")), text);
    }

    function test_7_activatingAgainDoesNotAskAgain() {
        const d = openConsole();
        const b = actionButton(d);
        b.forceActiveFocus(Qt.TabFocusReason);
        // The answer of test 4 is remembered: the same permissions are not asked again.
        compare(shell.mods.acceptedPermissions(modId).length, 2);
        keyClick(Qt.Key_Space);
        tryCompare(actionButton(d), "text", "Deactivate");
        verify(shell.modPermissionDialog === null || !shell.modPermissionDialog.visible);
    }

    function test_8_fitsTheWindowAtDoubleZoom() {
        Theme.zoom = 2.0;
        const d = openConsole();
        verify(d.width <= shell.width);
        verify(d.height <= shell.height);
        compare(walker.problems(d.contentItem), []);
        d.close();
        tryVerify(() => !d.visible);
        Theme.resetZoom();
    }
}
