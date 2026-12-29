import QtQuick
import QtTest
import Quarry.Controls

// "Open data file…": the import dialog on the application window, with temporary files and a
// temporary connection database.
TestCase {
    id: testCase

    property var shell: null
    property int fileCounter: 0

    name: "DataImport"
    when: windowShown
    width: 900
    height: 700
    visible: true

    A11y {
        id: walker
    }

    function dialog() {
        return shell.dataImportDialog;
    }

    function csvUrl() {
        const path = testTempDir + "/people-" + (++fileCounter) + ".csv";
        a11yProbe.writeFile(path, "id,name\n1,Ann\n2,Bob\n");
        return Qt.url("file:///" + path);
    }

    function openWith(urls) {
        shell.openDataFiles(urls);
        tryVerify(() => dialog().opened);
        tryVerify(() => !dialog().importer.loading, 10000);
    }

    function initTestCase() {
        const comp = Qt.createComponent(Qt.resolvedUrl("../../src/app/qml/MainWindow.qml"));
        compare(comp.status, Component.Ready, comp.errorString());
        shell = comp.createObject(testCase, {
            width: testCase.width,
            height: testCase.height,
            databasePath: testTempDir + "/data-import.db",
            providerDirectory: testPluginDir
        });
        verify(shell !== null);
        tryVerify(() => !shell.connections.model.loading, 10000);
    }

    function init() {
        Language.choice = Language.Choice.English;
        if (dialog()?.visible) {
            dialog().close();
            tryVerify(() => !dialog().visible);
        }
    }

    function test_commandIsRegistered() {
        const command = CommandRegistry.find("connection.openDataFile");
        verify(command !== null);
        verify(command.enabled);
    }

    function test_listsTheTablesAndIsAccessible() {
        openWith([csvUrl()]);
        const d = dialog();
        compare(d.importer.tables.count, 1);
        tryCompare(d.list, "count", 1);
        compare(walker.problems(d.contentItem), []);
        d.destinationCombo.currentIndex = 0; // an earlier test may have left a connection to offer
        compare(d.nameField.text, "people-" + fileCounter);
        verify(d.importButton.enabled, "a new connection is ready without choosing anything");
        d.nameField.text = " ";
        verify(!d.importButton.enabled);
        d.nameField.text = "People";
        verify(d.importButton.enabled);
        d.importer.tables.setIncluded(0, false);
        verify(!d.importButton.enabled);
        keyClick(Qt.Key_Escape);
        tryVerify(() => !d.visible);
    }

    function test_importWithTheKeyboard() {
        openWith([csvUrl()]);
        const d = dialog();
        const before = shell.connections.model.count;
        d.destinationCombo.currentIndex = 0;
        d.importButton.forceActiveFocus(Qt.TabFocusReason);
        keyClick(Qt.Key_Space);
        tryVerify(() => d.done, 10000);
        verify(d.outcome.includes("people"), d.outcome);
        tryCompare(shell.connections.model, "count", before + 1);
        verify(!d.importButton.enabled, "not imported twice");
    }

    function test_productionAsksForTheName() {
        const file = testTempDir + "/prod-data.db";
        a11yProbe.writeFile(file, "");
        shell.connections.prepare("");
        tryVerify(() => shell.connections.form.sshEnabled !== undefined);
        tryVerify(() => {
            shell.connections.form.setValue(0, file);
            return shell.connections.form.valid;
        });
        const spy = createTemporaryObject(spyComp, testCase, {
            target: shell.connections,
            signalName: "connectionSaved"
        });
        verify(shell.connections.save({
            "providerId": "sqlite",
            "name": "Live",
            "production": true,
            "acceptsDataFiles": true
        }));
        tryCompare(spy, "count", 1);
        openWith([csvUrl()]);
        const d = dialog();
        d.destinationCombo.currentIndex = 1 + d.importer.destinations.findIndex(x => x.name === "Live");
        verify(d.destination.production);
        d.startImport();
        tryVerify(() => d.productionDialog.opened);
        tryVerify(() => d.productionDialog.nameField.activeFocus);
        verify(!d.productionDialog.confirmButton.enabled);
        for (const ch of "Live")
            keyClick(ch);
        verify(d.productionDialog.confirmButton.enabled);
        keyClick(Qt.Key_Return);
        tryVerify(() => d.done, 10000);
    }

    Component {
        id: spyComp

        SignalSpy {}
    }
}
