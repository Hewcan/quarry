import QtQuick
import QtTest
import Quarry.Controls

// "Ask every time" end to end from QML: the connection dialog's "Password storage" choice, and the
// PasswordDialog that asks for the database password, driven by keyboard. The shell's SSH secret
// dialog is the same PasswordDialog component as the query tab's one; its answers reach a preflight
// with nothing waiting, which ignores them, so no server and no keychain are involved.
TestCase {
    id: testCase

    property var shell: null

    name: "Password"
    when: windowShown
    width: 900
    height: 800
    visible: true

    A11y {
        id: walker
    }

    Component {
        id: spyComp

        SignalSpy {}
    }

    // ---- helpers -----------------------------------------------------------------------------

    function overlay() {
        return shell.overlayItem;
    }

    function find(root, pred) {
        return walker.findAll(root, i => i.visible && pred(i))[0];
    }

    function text(str) {
        return find(overlay(), i => i.text === str);
    }

    function typeText(str) {
        for (const ch of str)
            keyClick(ch === " " ? Qt.Key_Space : ch);
    }

    function spy(target, signalName) {
        return createTemporaryObject(spyComp, testCase, {
            target: target,
            signalName: signalName
        });
    }

    // The loader behind sshSecretDialog is created by the first request.
    function passwordDialog() {
        if (!shell.sshSecretDialog) {
            shell.connections.preflight.secretRequested("warmup", "Warmup", false, false);
            tryVerify(() => shell.sshSecretDialog?.opened);
            shell.sshSecretDialog.close();
            tryVerify(() => !shell.sshSecretDialog.visible);
        }
        return shell.sshSecretDialog;
    }

    function ask(id, name, retry) {
        const dlg = passwordDialog();
        dlg.openFor(id, name, retry);
        tryVerify(() => dlg.opened);
        tryVerify(() => dlg.passwordField.activeFocus);
        return dlg;
    }

    function closeOverlays() {
        for (const d of [shell.connectionDialog, shell.sshSecretDialog])
            if (d && d.visible) {
                tryVerify(() => d.opened || !d.visible);
                d.close();
            }
        tryVerify(() => ![shell.connectionDialog, shell.sshSecretDialog].some(d => d && d.visible), 5000);
    }

    function initTestCase() {
        const comp = Qt.createComponent(Qt.resolvedUrl("../../src/app/qml/MainWindow.qml"));
        compare(comp.status, Component.Ready, comp.errorString());
        shell = comp.createObject(testCase, {
            width: testCase.width,
            height: testCase.height,
            databasePath: testTempDir + "/password-connections.db",
            providerDirectory: testPluginDir
        });
        verify(shell !== null);
        tryVerify(() => !shell.connections.model.loading, 10000);
    }

    function init() {
        closeOverlays();
        Language.choice = Language.Choice.English;
        shell.focusRegion(1);
    }

    // ---- the password prompt ------------------------------------------------------------------

    function test_enterSubmitsThePasswordAndTheFieldIsForgotten() {
        const dlg = ask("db1", "Main", false);
        compare(dlg.title, "Password required");
        compare(dlg.passwordField.accessibleName, "Password");
        compare(dlg.passwordField.echoMode, TextInput.Password);
        verify(text("Enter the password for “Main”. Quarry keeps it in memory until you close the application.") !== undefined);
        verify(text("The password was not accepted. Try again.") === undefined);
        compare(walker.problems(overlay()), []);
        const submitted = spy(dlg, "submitted");
        const dismissed = spy(dlg, "dismissed");
        typeText("hunter2");
        keyClick(Qt.Key_Return);
        compare(submitted.count, 1);
        compare(submitted.signalArguments[0][0], "db1");
        compare(submitted.signalArguments[0][1], "hunter2");
        tryVerify(() => !dlg.visible);
        compare(dismissed.count, 0);
        compare(dlg.passwordField.text, "");
    }

    function test_escapeDismissesAndNothingIsKept() {
        const dlg = ask("db2", "Other", false);
        const submitted = spy(dlg, "submitted");
        const dismissed = spy(dlg, "dismissed");
        typeText("abc");
        keyClick(Qt.Key_Escape);
        tryCompare(dismissed, "count", 1);
        compare(dismissed.signalArguments[0][0], "db2");
        compare(submitted.count, 0);
        tryVerify(() => !dlg.visible);
        compare(dlg.passwordField.text, "");

        // Asking again starts from an empty field
        dlg.openFor("db2", "Other", false);
        tryVerify(() => dlg.opened);
        compare(dlg.passwordField.text, "");
        keyClick(Qt.Key_Escape);
        tryVerify(() => !dlg.visible);
    }

    function test_theButtonsAreReachedByTab() {
        const dlg = ask("db3", "Third", false);
        const submitted = spy(dlg, "submitted");
        const dismissed = spy(dlg, "dismissed");
        typeText("x");
        keyClick(Qt.Key_Tab); // Cancel
        keyClick(Qt.Key_Space);
        tryCompare(dismissed, "count", 1);
        compare(submitted.count, 0);
        tryVerify(() => !dlg.visible);

        dlg.openFor("db3", "Third", false);
        tryVerify(() => dlg.passwordField.activeFocus);
        typeText("y");
        keyClick(Qt.Key_Tab); // Cancel
        keyClick(Qt.Key_Tab); // Connect
        keyClick(Qt.Key_Space);
        compare(submitted.count, 1);
        compare(submitted.signalArguments[0][1], "y");
        compare(dismissed.count, 1);
        tryVerify(() => !dlg.visible);
    }

    function test_aRefusedPasswordIsSaidInWords() {
        const dlg = ask("db4", "Fourth", true);
        verify(text("The password was not accepted. Try again.") !== undefined);
        compare(walker.problems(overlay()), []);
        keyClick(Qt.Key_Escape);
        tryVerify(() => !dlg.visible);
    }

    // ---- the connection dialog's "Ask every time" ---------------------------------------------

    function test_askEveryTimeIsChosenFromTheConnectionDialog() {
        CommandRegistry.trigger("connection.new");
        tryVerify(() => shell.connectionDialog?.opened);
        const dlg = shell.connectionDialog;
        tryVerify(() => dlg.searchField.activeFocus);
        dlg.pickEngine(dlg.catalog.find(c => c.key === "postgres"));
        tryVerify(() => shell.connections.form.hasSecret); // the plugin loads on a pool thread
        tryVerify(() => dlg.nameField.activeFocus);

        const combo = find(overlay(), i => i.accessibleName === "Password storage");
        verify(combo !== undefined, "no Password storage choice");
        const pw = find(overlay(), i => i.accessibleName === "Password" && i.Accessible.role === Accessible.EditableText);
        verify(pw !== undefined);
        compare(pw.echoMode, TextInput.Password);

        // The keychain is the default: nothing says "never saved" yet
        compare(dlg.draft().passwordMode, 1);
        verify(text("The password is asked for every time you connect. It is never saved.") === undefined);

        combo.currentIndex = 1;
        combo.activated(1);
        compare(dlg.draft().passwordMode, 2);
        verify(text("The password is asked for every time you connect. It is never saved.") !== undefined);
        compare(pw.placeholderText, "Used only to test; never saved");
        compare(walker.problems(overlay()), []);

        // Back to the keychain
        combo.currentIndex = 0;
        combo.activated(0);
        compare(dlg.draft().passwordMode, 1);
        verify(text("The password is asked for every time you connect. It is never saved.") === undefined);

        dlg.close();
        tryVerify(() => !dlg.visible);
    }
}
