import QtQuick
import QtTest
import Quarry.Controls

// The split view of the editor area: dividing by drag and by command, the active pane, resizing,
// closing and what is remembered. Temporary database, the real SQLite plugin.
TestCase {
    id: testCase

    property var shell: null

    name: "Split"
    when: windowShown
    width: 1000
    height: 700
    visible: true

    A11y {
        id: walker
    }

    function tabs() {
        return shell.editorTabs;
    }

    function area() {
        return shell.editorArea;
    }

    function panes() {
        return area().panes;
    }

    function view() {
        return area().currentEditor;
    }

    function handle() {
        return walker.findAll(shell.overlayItem.parent, i => i.objectName === "paneHandle" && i.visible)[0];
    }

    function openTabs(n) {
        for (let i = tabs().count; i < n; ++i)
            CommandRegistry.trigger("editor.newTab");
        tryCompare(tabs(), "count", n);
        tryVerify(() => view() !== null && view().visible);
    }

    function initTestCase() {
        const component = Qt.createComponent(Qt.resolvedUrl("../../src/app/qml/MainWindow.qml"));
        compare(component.status, Component.Ready, component.errorString());
        shell = component.createObject(testCase, {
            width: testCase.width,
            height: testCase.height,
            databasePath: testTempDir + "/split.db",
            providerDirectory: testPluginDir
        });
        verify(shell !== null);
        tryVerify(() => tabs().loaded, 10000);
    }

    function init() {
        while (tabs().count > 0)
            tabs().closeTab(0);
        panes().reset();
    }

    function test_splitByCommandAndClose() {
        openTabs(1);
        compare(CommandRegistry.find("view.splitRight").enabled, false);
        openTabs(2);
        const current = tabs().idOf(tabs().currentIndex);
        CommandRegistry.trigger("view.splitRight");
        tryVerify(() => panes().shownIds.length === 2);
        compare(panes().tree.dir, "row");
        verify(panes().activeId !== current);
        compare(tabs().idOf(tabs().currentIndex), panes().activeId);
        verify(handle() !== undefined);

        CommandRegistry.trigger("view.closePane");
        tryVerify(() => panes().tree === null);
        compare(tabs().count, 2);
        compare(tabs().idOf(tabs().currentIndex), current);
    }

    function test_choosingATabMovesItIntoTheActivePane() {
        openTabs(3);
        CommandRegistry.trigger("view.splitDown");
        tryVerify(() => panes().shownIds.length === 2);
        const shown = panes().shownIds;
        const hidden = [0, 1, 2].find(i => shown.indexOf(tabs().idOf(i)) < 0);
        const replaced = panes().activeId;
        tabs().currentIndex = hidden;
        compare(panes().shownIds.length, 2);
        verify(panes().shownIds.indexOf(replaced) < 0);
        compare(panes().activeId, tabs().idOf(hidden));
    }

    function test_focusingAPaneMakesItsTabCurrent() {
        openTabs(2);
        CommandRegistry.trigger("view.splitRight");
        tryVerify(() => panes().shownIds.length === 2);
        const other = panes().shownIds.find(id => id !== panes().activeId);
        const rect = area().arrangement.panes[other];
        const holder = walker.findAll(shell.overlayItem.parent, i => i.tabId === other && i.pane !== undefined)[0];
        verify(holder);
        mouseClick(holder, rect.width / 2, rect.height / 2);
        tryCompare(panes(), "activeId", other);
        compare(tabs().idOf(tabs().currentIndex), other);
    }

    function test_eachPaneHasItsOwnToolbarAboveItsEditor() {
        openTabs(2);
        CommandRegistry.trigger("view.splitRight");
        tryVerify(() => panes().shownIds.length === 2);
        const bars = () => walker.findAll(area(), i => i.toolRow !== undefined && i.visible);
        tryVerify(() => bars().length === 2);
        for (const bar of bars()) {
            const holder = bar.parent;
            verify(holder !== null);
            tryVerify(() => bar.width < area().width, 5000, "the bar is as wide as its pane");
        }
        const idle = bars().find(bar => !bar.activePane);
        const idleX = idle.mapToItem(area(), 0, 0).x;
        const before = panes().activeId;
        verify(idle.runButton.enabled);
        compare(idle.cancelButton.enabled, false);
        // Reaching a button of the other pane makes that pane the active one.
        idle.runButton.forceActiveFocus(Qt.TabFocusReason);
        tryVerify(() => panes().activeId !== before);
        tryVerify(() => area().runButton !== null && area().runButton.mapToItem(area(), 0, 0).x >= idleX);
        tryVerify(() => area().runButton.mapToItem(null, 0, 0).y < view().mapToItem(null, 0, 0).y);
    }

    function test_closingTheActiveTabLeavesItsNeighbourPane() {
        openTabs(2);
        CommandRegistry.trigger("view.splitRight");
        tryVerify(() => panes().shownIds.length === 2);
        const other = panes().shownIds.find(id => id !== panes().activeId);
        tabs().closeTab(tabs().currentIndex);
        tryVerify(() => panes().tree === null);
        compare(panes().activeId, other);
    }

    function test_fourPanesAtMostAndHandlesResizeByKeyboard() {
        openTabs(5);
        for (let i = 0; i < 3; ++i)
            CommandRegistry.trigger("view.splitRight");
        compare(panes().shownIds.length, 4);
        compare(CommandRegistry.find("view.splitRight").enabled, false);
        panes().reset();
        CommandRegistry.trigger("view.splitRight");
        tryVerify(() => handle() !== undefined);
        const before = panes().tree.ratio;
        handle().forceActiveFocus(Qt.TabFocusReason);
        keyClick(Qt.Key_Right);
        verify(panes().tree.ratio > before);
        compare(walker.problems(area()), []);
    }

    function test_draggingATabOntoTheViewSplitsIt() {
        openTabs(2);
        const tab = area().tabBar.itemAt(0);
        const id = tabs().idOf(0);
        const shownView = view();
        const at = tab.mapFromItem(shownView, shownView.width - 20, shownView.height / 2);
        mousePress(tab, tab.width / 2, tab.height / 2);
        mouseMove(tab, tab.width / 2, tab.height);
        mouseMove(tab, at.x, at.y);
        tryVerify(() => area().splitDrop !== null);
        compare(area().splitDrop.side, "right");
        mouseRelease(tab, at.x, at.y);
        tryVerify(() => panes().shownIds.length === 2);
        compare(panes().tree.dir, "row");
        compare(panes().tree.b.tab, id);
        compare(area().splitDrop, null);
    }
}
