import QtQuick
import QtTest
import Quarry.Controls

// The session manager (H32) driven by the keyboard: SessionsDialog and its confirmation, over a
// stand-in for the SessionsController (tst_sessions_controller covers the real one). What matters
// here: nothing ends without the confirmation, a production connection wants its name, the own
// session has no way to be ended, and everything has a name for a screen reader.
TestCase {
    id: testCase

    property var dlg: null

    name: "Sessions"
    when: windowShown
    width: 1000
    height: 800
    visible: true

    A11y {
        id: walker
    }

    QtObject {
        id: fake

        property string connectionName: "Shop"
        property bool production: false
        property var sessions: []
        property bool busy: false
        property bool limited: false
        property bool truncated: false
        property string errorTitle: ""
        property string errorMessage: ""
        property string errorDetail: ""
        property var calls: []

        signal announcement(string text, bool assertive)

        function open(id) {
            calls.push("open " + id);
            sessions = testCase.rows(["1", "2", "3"]);
        }

        function refresh() {
            calls.push("refresh");
        }

        function close() {
            calls.push("close");
        }

        function terminate(id, typedName) {
            calls.push("terminate " + id + " [" + typedName + "]");
            return true;
        }
    }

    function rows(ids) {
        return ids.map(id => ({
                    "id": id,
                    "user": "ann",
                    "database": "shop",
                    "client": "10.0.0.5",
                    "application": "psql",
                    "state": "active",
                    "duration": "3 s",
                    "query": id === "1" ? "" : "SELECT " + id,
                    "blockedBy": id === "3" ? "2" : "",
                    "own": id === "1",
                    "start": ""
                }));
    }

    function find(root, pred) {
        return walker.findAll(root, i => i.visible && pred(i))[0];
    }

    function initTestCase() {
        const comp = Qt.createComponent(Qt.resolvedUrl("../../src/app/qml/SessionsDialog.qml"));
        compare(comp.status, Component.Ready, comp.errorString());
        dlg = comp.createObject(testCase, {
            "controller": fake
        });
        verify(dlg !== null);
    }

    function init() {
        fake.production = false;
        fake.busy = false;
        fake.limited = false;
        fake.errorMessage = "";
        dlg.openFor("c1");
        tryVerify(() => dlg.opened);
        tryVerify(() => dlg.list.activeFocus);
        fake.calls = [];
    }

    function cleanup() {
        dlg.confirmDialog.close();
        tryVerify(() => !dlg.confirmDialog.visible);
        dlg.close();
        tryVerify(() => !dlg.visible);
    }

    function test_listIsReadableWithTheKeyboard() {
        compare(dlg.title, "Sessions of Shop");
        compare(dlg.list.count, 3);
        compare(dlg.list.currentIndex, 0);
        compare(walker.problems(dlg.contentItem), []);
        compare(walker.dialogProblems(dlg), []);
        compare(dlg.list.currentItem.Accessible.name, "Session 1, opened by Quarry, ann@shop, 10.0.0.5, psql, active for 3 s");
        keyClick(Qt.Key_Down);
        keyClick(Qt.Key_Down);
        compare(dlg.list.currentItem.Accessible.name, "Session 3, Blocked by session 2, ann@shop, 10.0.0.5, psql, active for 3 s, SELECT 3");
        compare(dlg.queryField.text, "SELECT 3");
        // Blocked is said in words, not only with the color of the icon.
        verify(find(dlg.list.currentItem, i => i.text === "Blocked by session 2") !== undefined);
        // Tab goes to the query, then the buttons.
        keyClick(Qt.Key_Tab);
        verify(dlg.queryField.activeFocus);
        keyClick(Qt.Key_Tab);
        verify(dlg.terminateButton.activeFocus);
        keyClick(Qt.Key_Tab);
        verify(dlg.closeButton.activeFocus);
        keyClick(Qt.Key_Tab);
        verify(dlg.refreshButton.activeFocus);
        keyClick(Qt.Key_Space);
        compare(fake.calls, ["refresh"]);
        keyClick(Qt.Key_Escape);
        tryVerify(() => !dlg.visible);
        compare(fake.calls, ["refresh", "close"]);
    }

    function test_refreshKeepsTheCurrentSession() {
        dlg.list.currentIndex = 2;
        fake.sessions = rows(["1", "3", "4"]);
        compare(dlg.list.currentIndex, 1);
        compare(dlg.current.id, "3");
        fake.sessions = rows(["1", "2", "4", "5", "3"]); // further down than the old list was long
        compare(dlg.list.currentIndex, 4);
        fake.sessions = rows(["1", "3"]); // and back up, past the new end
        compare(dlg.current.id, "3");
        fake.sessions = rows(["1", "4"]); // it is gone
        compare(dlg.list.currentIndex, 0);
        fake.sessions = [];
        compare(dlg.current, null);
        verify(!dlg.terminateButton.enabled);
    }

    function test_ownSessionCannotBeTerminated() {
        verify(dlg.current.own);
        verify(!dlg.terminateButton.enabled);
        compare(dlg.terminateButton.Accessible.description, "Quarry opened this session: it cannot be terminated from here.");
        keyClick(Qt.Key_Delete);
        verify(!dlg.confirmDialog.visible);
        compare(fake.calls, []);
    }

    function test_terminateAsksFirst() {
        keyClick(Qt.Key_Down);
        keyClick(Qt.Key_Delete);
        const confirm = dlg.confirmDialog;
        tryVerify(() => confirm.opened);
        compare(walker.problems(confirm.contentItem), []);
        compare(walker.dialogProblems(confirm), []);
        verify(confirm.accessibleDescription.includes("session 2"));
        verify(!confirm.nameField.visible);
        // The safe button has the focus: Enter or Space by reflex ends nothing.
        tryVerify(() => confirm.cancelButton.activeFocus);
        keyClick(Qt.Key_Space);
        tryVerify(() => !confirm.visible);
        compare(fake.calls, []);
        tryVerify(() => dlg.list.activeFocus);

        keyClick(Qt.Key_Delete);
        tryVerify(() => confirm.cancelButton.activeFocus);
        keyClick(Qt.Key_Tab);
        verify(confirm.terminateButton.activeFocus);
        keyClick(Qt.Key_Space);
        tryVerify(() => !confirm.visible);
        compare(fake.calls, ["terminate 2 []"]);
        tryVerify(() => dlg.list.activeFocus);
    }

    function test_productionNeedsTheName() {
        fake.production = true;
        keyClick(Qt.Key_Down);
        keyClick(Qt.Key_Delete);
        const confirm = dlg.confirmDialog;
        tryVerify(() => confirm.opened);
        tryVerify(() => confirm.nameField.activeFocus);
        compare(walker.problems(confirm.contentItem), []);
        verify(!confirm.terminateButton.enabled);
        for (const ch of "shop")
            keyClick(ch);
        verify(!confirm.terminateButton.enabled, "capitals count");
        confirm.nameField.text = "Shop";
        verify(confirm.terminateButton.enabled);
        confirm.terminateButton.clicked();
        tryVerify(() => !confirm.visible);
        compare(fake.calls, ["terminate 2 [Shop]"]);
        // The name is asked again the next time.
        keyClick(Qt.Key_Delete);
        tryVerify(() => confirm.opened);
        compare(confirm.nameField.text, "");
        verify(!confirm.terminateButton.enabled);
    }

    function test_busyErrorsAndNotices() {
        dlg.list.currentIndex = 1;
        fake.busy = true;
        verify(!dlg.terminateButton.enabled);
        keyClick(Qt.Key_Delete);
        verify(!dlg.confirmDialog.visible);
        fake.busy = false;
        fake.limited = true;
        fake.errorTitle = "Session 2 was not terminated";
        fake.errorMessage = "You do not have permission.";
        verify(find(dlg.contentItem, i => i.text === fake.errorMessage) !== undefined);
        verify(find(dlg.contentItem, i => String(i.text).startsWith("Some details are missing")) !== undefined);
        compare(walker.problems(dlg.contentItem), []);
        fake.announcement("Session 2 was terminated.", false);
        compare(dlg.lastAnnouncement, "Session 2 was terminated.");
    }

    function test_spanishAndZoom() {
        Language.choice = Language.Choice.Spanish;
        compare(dlg.title, "Sesiones de Shop");
        compare(dlg.terminateButton.text, "Terminar…");
        Language.choice = Language.Choice.English;
        Theme.zoom = 2.0;
        verify(dlg.height <= testCase.height);
        verify(dlg.list.height > 0);
        Theme.resetZoom();
    }
}
