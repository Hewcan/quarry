import QtQuick
import QtTest
import Quarry.Controls

// The ER diagram tab (H29) through the main window with the real SQLite plugin: the canvas must get
// the room the lists do not need, at any window size.
TestCase {
    id: testCase

    property var shell: null

    name: "ErDiagramTab"
    when: windowShown
    width: 1200
    height: 700
    visible: true

    A11y {
        id: walker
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
            databasePath: testTempDir + "/er-diagram.db",
            providerDirectory: testPluginDir
        });
        verify(shell !== null);
        tryVerify(() => !shell.connections.model.loading, 10000);
        tryVerify(() => shell.editorTabs.loaded, 10000);
    }

    function cleanupTestCase() {
        while (shell.editorTabs.count > 0)
            shell.editorTabs.closeTab(0);
        for (let i = shell.connections.model.count - 1; i >= 0; --i)
            shell.connections.remove(shell.connections.model.get(i).connectionId);
        tryCompare(shell.connections.model, "count", 0);
    }

    function test_theCanvasHasRoomAtAnyWindowSize() {
        const spy = createTemporaryObject(spyComp, testCase, {
            target: shell.connections,
            signalName: "connectionSaved"
        });
        shell.connections.openSqliteFile(Qt.url("file:///" + testSampleDb));
        tryCompare(spy, "count", 1);
        verify(shell.editorTabs.openDiagram(spy.signalArguments[0][0], ["main"]) >= 0);
        const diagram = () => walker.findAll(shell.editorArea, i => i.isDiagram === true && i.visible)[0];
        tryVerify(() => diagram() !== undefined);
        const tab = diagram();
        tryCompare(tab, "view", "ready", 20000);
        // Loaded already fitted: the whole drawing, not shrunk to the 10% floor.
        const fitted = () => Math.min(1, tab.canvas.width / tab.info.width, tab.canvas.height / tab.info.height);
        tryVerify(() => tab.canvas.width > 100 && Math.abs(tab.zoom - fitted()) < 0.001, 5000,
                  "zoom " + tab.zoom);

        // 640 is the window's minimum width.
        for (const width of [1200, 640, 1920, 900]) {
            shell.width = width;
            wait(200);
            const where = "window " + width + ": canvas " + tab.canvas.width + " of " + tab.width;
            tryVerify(() => tab.width > 0 && tab.width <= width && tab.canvas.width >= tab.width * 0.4, 5000, where);
            tryVerify(() => tab.tableList.width > 0 && tab.tableList.width <= Theme.controlHeight * 12, 5000, where);
        }
    }
}
