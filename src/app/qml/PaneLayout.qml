import QtQuick
import Quarry.Controls

// How the editor area is divided: a binary tree of panes, each showing one tab. The active pane
// holds the current tab, so everything that follows the current tab follows the focused pane.
// A node is {tab: id} or {dir: "row"|"column", ratio, a, b}; `tree` is null with a single pane.
QtObject {
    id: root

    required property var tabs // EditorTabsModel
    property var tree: null
    property string activeId: ""
    property bool restored: false
    property bool syncing: false
    readonly property int maxPanes: 4
    readonly property var shownIds: tree ? leaves(tree) : activeId !== "" ? [activeId] : []

    function leaves(node) {
        return node.tab !== undefined ? [node.tab] : leaves(node.a).concat(leaves(node.b));
    }

    function branch(dir, ratio, a, b) {
        return {
            dir: dir,
            ratio: ratio,
            a: a,
            b: b
        };
    }

    // The tree without the leaves `keep` rejects: the sibling takes the room.
    function prune(node, keep) {
        if (node.tab !== undefined)
            return keep(node.tab) ? node : null;
        const a = prune(node.a, keep);
        const b = prune(node.b, keep);
        return a && b ? branch(node.dir, node.ratio, a, b) : a || b;
    }

    function swapLeaf(node, id, other) {
        if (node.tab !== undefined)
            return node.tab === id ? other : node;
        return branch(node.dir, node.ratio, swapLeaf(node.a, id, other), swapLeaf(node.b, id, other));
    }

    function allIds() {
        const ids = [];
        for (let i = 0; i < tabs.count; ++i)
            ids.push(tabs.idOf(i));
        return ids;
    }

    function rowOf(id) {
        return allIds().indexOf(id);
    }

    function currentId() {
        return tabs.currentIndex >= 0 ? tabs.idOf(tabs.currentIndex) : "";
    }

    // Follows the model: closed tabs leave their pane, a tab that becomes current and is not on
    // screen takes the active pane.
    function sync() {
        if (syncing)
            return;
        syncing = true;
        if (!restored && tabs.count > 0) {
            restored = true;
            tree = stored();
        }
        let current = currentId();
        if (tree) {
            const ids = allIds();
            let next = prune(tree, id => ids.indexOf(id) >= 0);
            if (next && activeId !== "" && ids.indexOf(activeId) < 0) {
                // The active pane's tab was closed: the neighbour pane takes over.
                const shown = leaves(next);
                if (shown.indexOf(current) < 0)
                    current = shown[0];
                tabs.currentIndex = rowOf(current);
            } else if (next && leaves(next).indexOf(current) < 0) {
                const shown = leaves(next);
                next = swapLeaf(next, shown.indexOf(activeId) >= 0 ? activeId : shown[0], {
                    tab: current
                });
            }
            tree = next && next.tab === undefined ? next : null;
        }
        activeId = current;
        save();
        syncing = false;
    }

    // Drops the tab on a side ("left", "right", "top", "bottom") of the pane showing `targetId`.
    // Returns false when there is no room or nothing to divide.
    function split(tabId, targetId, side) {
        const ids = allIds();
        let next = tree ?? {
            tab: activeId
        };
        if (tabId === targetId) {
            // Dropped on itself: another tab fills the half it leaves.
            const shown = leaves(next);
            const other = ids.find(id => shown.indexOf(id) < 0);
            if (other === undefined)
                return false;
            next = swapLeaf(next, tabId, {
                tab: other
            });
            targetId = other;
        } else {
            next = prune(next, id => id !== tabId);
        }
        if (!next || leaves(next).length >= maxPanes || leaves(next).indexOf(targetId) < 0)
            return false;
        const added = {
            tab: tabId
        };
        const target = {
            tab: targetId
        };
        const before = side === "left" || side === "top";
        const dir = side === "left" || side === "right" ? "row" : "column";
        syncing = true;
        tree = swapLeaf(next, targetId, branch(dir, 0.5, before ? added : target, before ? target : added));
        activeId = tabId;
        tabs.currentIndex = rowOf(tabId);
        syncing = false;
        save();
        return true;
    }

    // Splits the active pane, putting there the first tab that is not on screen.
    function splitActive(side) {
        const other = allIds().find(id => shownIds.indexOf(id) < 0);
        return other !== undefined && split(other, activeId, side);
    }

    // The tab stays open; only its pane goes.
    function closeActive() {
        if (!tree)
            return;
        const next = prune(tree, id => id !== activeId);
        const current = leaves(next)[0];
        syncing = true;
        tree = next.tab === undefined ? next : null;
        activeId = current;
        tabs.currentIndex = rowOf(current);
        syncing = false;
        save();
    }

    function reset() {
        tree = null;
        save();
    }

    // Rectangles for an area of width × height: `panes` by tab id and the `handles` between them.
    // `path` leads to a handle's node ("a"/"b" per level).
    function arrange(width, height, gap) {
        const panes = {};
        const handles = [];
        const walk = (node, x, y, w, h, path) => {
            if (node.tab !== undefined) {
                panes[node.tab] = Qt.rect(x, y, w, h);
                return;
            }
            const row = node.dir === "row";
            const room = (row ? w : h) - gap;
            const first = Math.round(room * node.ratio);
            walk(node.a, x, y, row ? first : w, row ? h : first, path + "a");
            walk(node.b, row ? x + first + gap : x, row ? y : y + first + gap, row ? room - first : w, row ? h : room - first, path + "b");
            handles.push({
                path: path,
                row: row,
                x: row ? x + first : x,
                y: row ? y : y + first,
                width: row ? gap : w,
                height: row ? h : gap,
                start: row ? x : y,
                room: room,
                ratio: node.ratio
            });
        };
        if (tree)
            walk(tree, 0, 0, width, height, "");
        else if (activeId !== "")
            panes[activeId] = Qt.rect(0, 0, width, height);
        return {
            panes: panes,
            handles: handles
        };
    }

    function setRatio(path, ratio) {
        const set = (node, rest) => rest === "" ? branch(node.dir, Math.max(0.15, Math.min(0.85, ratio)), node.a, node.b) : rest[0] === "a" ? branch(node.dir, node.ratio, set(node.a, rest.slice(1)), node.b) : branch(node.dir, node.ratio, node.a, set(node.b, rest.slice(1)));
        tree = set(tree, path);
    }

    function save() {
        if (restored)
            LayoutStore.setValue("editorPanes", tree ? JSON.stringify(tree) : "");
    }

    function stored() {
        const text = String(LayoutStore.value("editorPanes", ""));
        if (text === "")
            return null;
        try {
            return JSON.parse(text);
        } catch (e) {
            return null; // edited by hand: one pane
        }
    }

    property Connections follow: Connections {
        target: root.tabs

        function onCurrentIndexChanged() {
            root.sync();
        }
    }

    onShownIdsChanged: tabs.setShownTabs(shownIds)
    Component.onCompleted: sync()
}
