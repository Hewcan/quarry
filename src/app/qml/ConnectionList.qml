pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import Quarry.Controls

// The sidebar content: one tree. Its roots are the folders the user made and the saved connections
// that are in none; expanding a connection connects and lists its schema lazily (database, folders,
// tables, columns...). Keyboard: Up/Down move, Right expands or goes to the first child, Left
// collapses or goes to the parent, Home/End, Enter toggles (Enter on a table, view or materialized
// view opens its data), letters jump to the next node starting with them, Delete deletes a
// connection or a folder after confirming, F2 renames a folder, Shift+F10 / Menu / right click open
// the context menu. Collapsing does not disconnect; "Disconnect" does. There is one Tab stop for the
// whole tree (roving selection). Connections are dragged between folders, or moved from their menu.
Item {
    id: root

    required property var connections // ConnectionController
    property string newShortcut: ""
    // The last thing sent to the screen reader (tests read it; it is not shown).
    property string lastAnnouncement: ""
    // Bumped when the data of a node changes, so the "current" properties below re-read it.
    property int revision: 0

    readonly property alias tree: treeLoader.item
    readonly property alias newButton: newBtn
    readonly property alias menu: actionMenu
    readonly property var passwordDialog: passwordLoader.item
    readonly property alias newFolderButton: headerNewFolder
    // The folder menu and dialogs, null until folderTools() makes them.
    readonly property var folderDialogs: toolsLoader.item
    // The connection being dragged ("" = none) and the folder it would go to if dropped now ("" =
    // the top level, null = nowhere: outside the tree, or where it already is).
    property string dragId: ""
    property var dropFolder: null
    // The current node belongs to a connection (a folder of connections does not).
    readonly property bool hasCurrent: currentId !== ""
    // The connection the current node belongs to. Always read from the selection model: it holds a
    // persistent index, so it never goes stale when nodes are replaced (a copy kept in a property would).
    readonly property string currentId: {
        root.revision;
        return tree ? connections.tree.connectionIdOf(tree.selectionModel.currentIndex) : "";
    }
    readonly property string currentName: rootRole(SchemaTreeModel.NameRole, "")
    readonly property bool currentProduction: rootRole(SchemaTreeModel.ProductionRole, false)
    readonly property bool currentConnected: hasCurrent && connections.tree.connectedIds.includes(currentId)
    // {openable, hasDdl, connectionId, parts, kind, name} of the current node: a table, view or
    // materialized view can be opened as a data tab (Enter, or the Open data command).
    readonly property var currentObject: tree ? connections.tree.objectOf(tree.selectionModel.currentIndex) : ({
            "openable": false
        })
    // Where a new table asked for from the current node goes ({valid: false}: nowhere).
    readonly property var currentTableScope: {
        root.revision;
        void connections.tree.connectedIds;
        return tree ? connections.tree.tableScopeOf(tree.selectionModel.currentIndex) : ({
                "valid": false
            });
    }
    // The migration of the current node ({valid: false} when it is not a migration leaf).
    readonly property var currentMigration: tree ? connections.tree.migrationOf(tree.selectionModel.currentIndex) : ({
            "valid": false
        })
    // First thing F6 / Mod+1 should land on.
    readonly property Item defaultFocus: tree ?? (newBtn.visible ? newBtn : headerNew)

    // ---- tree search (H12 phase A) ----
    // Why the box filters (a SchemaTreeModel.FilterScope); remembered between sessions, the text is not.
    property int filterScope: Math.max(0, Math.min(SchemaTreeModel.Migrations, Number(LayoutStore.value("treeFilterScope", SchemaTreeModel.Everything)) || 0))
    readonly property alias filterField: filterInput
    readonly property alias filterMenu: scopeMenu
    readonly property alias filterButton: scopeButton
    // There is a tree to search.
    readonly property bool filterAvailable: treeLoader.active
    // Some connection has a migrations folder configured (the option is off otherwise).
    property bool migrationsAvailable: false
    // The view shows the filtered tree.
    property bool filterOn: false
    // The nodes that were expanded before the search began: the tree goes back to them.
    property var savedExpansion: []
    // The branches open during this search: savedExpansion, then what the user opens or folds.
    property var openKeys: []
    property string lastFilterAnnouncement: ""
    // A search was just sent: the folders of connections with results open once.
    property bool openMatches: false
    readonly property string filterSummary: summaryText()

    signal newRequested
    signal openSqliteRequested
    signal editRequested(string id)
    signal duplicateRequested(string id)
    signal reconnectRequested(string id)
    signal deleteRequested(string id)
    signal openDataRequested(var object)
    // "Show structure" of a table, view or materialized view, or Enter and "Show DDL" on a sequence,
    // function, procedure or trigger (same shape as openDataRequested).
    signal showStructureRequested(var object)
    // "Edit table…" (same shape) and "New table…" (SchemaTreeModel.tableScopeOf()).
    signal editTableRequested(var object)
    signal newTableRequested(var scope)
    // A migration leaf of the Migrations folder: {valid, connectionId, database, name, state, batch}.
    signal openMigrationRequested(var migration)
    // "Migrations…" on a database node, or on a SQLite / fixed-database connection:
    // SchemaTreeModel.migrationScopeOf() of that node.
    signal migrationSettingsRequested(var scope)
    // "Dump..." and "Restore..." (H14): the connection and the database the node sits in ("" = its own).
    signal dumpRequested(string id, string database)
    signal restoreRequested(string id, string database)
    // "Server sessions…" (H32).
    signal sessionsRequested(string id)

    // MigrationController (optional): pending migrations next to each linked connection.
    property var migrations: null
    // DumpController (optional): without it the Dump and Restore entries are not offered.
    property var dump: null
    // SessionsController (optional): without it "Server sessions…" is not offered.
    property var sessions: null

    function pendingOf(id) {
        if (migrations === null)
            return -1;
        const n = migrations.pendingCounts[id];
        return n === undefined ? -1 : n;
    }

    function rootRole(role, fallback) {
        root.revision;
        return hasCurrent ? connections.tree.data(connections.tree.connectionOf(tree.selectionModel.currentIndex), role) : fallback;
    }

    function selectId(id) {
        selectIndex(connections.tree.indexOfConnection(id));
    }

    // Makes a root, or a connection in a folder, current; its folder opens.
    function selectIndex(idx) {
        if (!idx.valid || !tree)
            return;
        // The view counts its rows on the next layout pass.
        tree.forceLayout();
        for (const folder of connections.tree.ancestorsOf(idx)) {
            tree.expandRow(tree.rowAtIndex(folder));
            tree.forceLayout();
        }
        reopenMoved();
        tree.selectionModel.setCurrentIndex(idx, ItemSelectionModel.ClearAndSelect);
        const row = tree.rowAtIndex(idx);
        if (row >= 0)
            tree.positionViewAtRow(row, TableView.Contain);
    }

    // Shows a node that was found by SchemaTreeModel::reveal(): expands the branches above it,
    // makes it current and gives the tree the focus.
    function revealIndex(target, ancestors) {
        if (!tree)
            return;
        for (const a of ancestors) {
            const r = tree.rowAtIndex(a);
            if (r >= 0 && !tree.isExpanded(r))
                tree.expand(r);
        }
        // The view counts its rows on the next layout pass: goTo() would still see the old count.
        tree.forceLayout();
        const row = tree.rowAtIndex(target);
        if (row < 0)
            return;
        tree.selectionModel.setCurrentIndex(target, ItemSelectionModel.ClearAndSelect);
        tree.positionViewAtRow(row, TableView.Contain);
        tree.forceActiveFocus(Qt.TabFocusReason);
        announce(qsTr("%1 selected in the tree").arg(connections.tree.data(target, SchemaTreeModel.NameRole)), false);
    }

    // ---- folders of connections ----

    function folderTools() {
        toolsLoader.active = true;
        return toolsLoader.item;
    }

    function toggleCurrent() {
        const row = tree ? tree.cursorRow() : -1;
        if (row >= 0 && tree.hasChildNodes(row))
            tree.toggleRow(row);
    }

    // Opens the folders the user left open: the view forgets them on a reset, and a folder that was
    // empty has nothing to open until a connection arrives.
    function openFolders() {
        const t = connections.tree;
        if (!tree || filterOn || t.filterActive)
            return;
        // The folders are the first rows of the top level: no need to walk what is under the rest.
        for (let r = 0; r < t.rowCount(); ++r) {
            const idx = t.index(r, 0);
            if (t.data(idx, SchemaTreeModel.KindRole) !== "connectionFolder")
                return;
            if (t.data(idx, SchemaTreeModel.FolderCollapsedRole) || !t.hasChildren(idx))
                continue;
            tree.forceLayout();
            const row = tree.rowAtIndex(idx);
            if (row >= 0 && !tree.isExpanded(row))
                tree.expand(row);
        }
    }

    // The view forgets what was open under a row that moves to another folder: kept before the move
    // as {id, open: the keys below the connection}, and opened again once its new row is there.
    property var movedOpen: []

    function rememberMoved(idx) {
        const key = connections.tree.keyOf(idx);
        const open = expandedKeys().filter(k => k === key || k.startsWith(key + "\x1f")).map(k => k.slice(key.length));
        if (open.length > 0)
            movedOpen.push({
                "id": connections.tree.connectionIdOf(idx),
                "open": open
            });
    }

    function reopenMoved() {
        movedOpen = movedOpen.filter(moved => {
            const idx = connections.tree.indexOfConnection(moved.id);
            if (!tree || !idx.valid)
                return false;
            tree.forceLayout();
            if (tree.rowAtIndex(idx) < 0)
                return true; // its folder is not open yet: selectIndex() opens it
            const chain = chainKeys(idx);
            const key = chain[chain.length - 1];
            reopen(chain.slice(0, -1).concat(moved.open.map(k => key + k)), []);
            return false;
        });
    }

    // The folder the dragged connection would go to from a point of the scene.
    function dropFolderAt(scenePoint) {
        const at = tree.mapFromItem(null, scenePoint);
        if (!tree.contains(at))
            return null;
        const row = tree.cellAtPosition(tree.contentItem.mapFromItem(null, scenePoint), true).y;
        const t = connections.tree;
        let folder = "";
        if (row >= 0) {
            const idx = tree.index(row, 0);
            const owner = t.connectionOf(idx);
            folder = t.data(owner.valid ? owner : idx, SchemaTreeModel.FolderIdRole);
        }
        return folder === t.data(t.indexOfConnection(dragId), SchemaTreeModel.FolderIdRole) ? null : folder;
    }

    function endDrag(drop) {
        const id = dragId;
        const folder = dropFolder;
        dragId = "";
        dropFolder = null;
        if (drop && id !== "" && folder !== null)
            connections.moveToFolder(id, folder);
    }

    function popupMenu(item, index) {
        if (connections.tree.data(index, SchemaTreeModel.KindRole) === "connectionFolder") {
            folderTools().popup(item, connections.tree.data(index, SchemaTreeModel.FolderIdRole), item === root.tree ? 0 : item.height);
            return;
        }
        actionMenu.targetId = connections.tree.connectionIdOf(index);
        actionMenu.isConnection = connections.tree.data(index, SchemaTreeModel.KindRole) === "connection";
        actionMenu.object = connections.tree.objectOf(index);
        actionMenu.tableScope = connections.tree.tableScopeOf(index);
        actionMenu.migrationScope = migrations !== null ? connections.tree.migrationScopeOf(index) : ({
                "valid": false
            });
        actionMenu.database = connections.tree.databaseOf(index);
        // Only for engines the core can dump (not MySQL, SQL Server or ODBC) and not through an SSH tunnel.
        actionMenu.dumpAvailable = dump !== null && dump.infoFor(actionMenu.targetId, actionMenu.database).supported === true;
        actionMenu.sessionsAvailable = sessions !== null && sessions.available(actionMenu.targetId);
        actionMenu.popup(item, Theme.spacing * 2, item === root.tree ? 0 : item.height);
    }

    function announce(text, assertive) {
        lastAnnouncement = text;
        (tree ?? root).Accessible.announce(text, assertive ? Accessible.Assertive : Accessible.Polite);
    }

    // ---- tree search ----

    function scopeLabel(scope) {
        switch (scope) {
        case SchemaTreeModel.Connections:
            return qsTr("Filter by connections");
        case SchemaTreeModel.Databases:
            return qsTr("Filter by databases");
        case SchemaTreeModel.Tables:
            return qsTr("Filter by tables and indexes");
        case SchemaTreeModel.Views:
            return qsTr("Filter by views");
        case SchemaTreeModel.Users:
            return qsTr("Filter by users");
        case SchemaTreeModel.Migrations:
            return qsTr("Filter by migrations");
        default:
            return qsTr("Filter by everything");
        }
    }

    function summaryText() {
        const t = connections.tree;
        if (!t.filterActive)
            return "";
        return t.filterIncomplete ? qsTr("%n result(s); connect or expand to search more", "", t.filterCount) : qsTr("%n result(s)", "", t.filterCount);
    }

    function refreshMigrations() {
        let any = false;
        if (migrations !== null) {
            const model = connections.model;
            for (let i = 0; i < model.count && !any; ++i)
                any = migrations.isConfiguredAny(model.get(i).connectionId);
        }
        migrationsAvailable = any;
        if (!any && filterScope === SchemaTreeModel.Migrations)
            filterScope = SchemaTreeModel.Everything;
    }

    function focusFilter() {
        if (!filterAvailable) {
            defaultFocus.forceActiveFocus(Qt.TabFocusReason);
            return;
        }
        filterInput.forceActiveFocus(Qt.TabFocusReason);
        filterInput.selectAll();
    }

    // Sends the box to the model: the text after the typing delay, a new scope at once.
    function applyFilter() {
        const t = connections.tree;
        if (tree && filterInput.text.trim() !== "" && !t.filterActive && !filterOn) {
            savedExpansion = expandedKeys();
            openKeys = savedExpansion;
        }
        openMatches = true;
        t.setFilter(filterInput.text, filterScope);
    }

    // The nodes that are open now.
    function expandedKeys() {
        const keys = [];
        if (!tree)
            return keys;
        for (let r = 0; r < tree.rows; ++r)
            if (tree.isExpanded(r))
                keys.push(connections.tree.keyOf(tree.index(r, 0)));
        return keys;
    }

    // The keys of a node and of everything above it.
    function chainKeys(idx) {
        const t = connections.tree;
        if (!idx.valid)
            return [];
        const keys = t.ancestorsOf(idx).map(a => t.keyOf(a));
        keys.push(t.keyOf(idx));
        return keys;
    }

    // Opens `expandKeys` and the branches above `chain`, and makes the last of `chain` current again
    // unless something chose a current node meanwhile. Only nodes already loaded are opened.
    function reopen(expandKeys, chain) {
        const t = connections.tree;
        const open = expandKeys.concat(chain.slice(0, -1));
        const found = t.indexesOfKeys(open.concat(chain.slice(-1)));
        const last = chain.length > 0 ? chain[chain.length - 1] : "";
        let current = null;
        for (const idx of found) {
            const key = t.keyOf(idx);
            if (key === last)
                current = idx;
            if (!open.includes(key))
                continue;
            const r = tree.rowAtIndex(idx);
            if (r >= 0 && !tree.isExpanded(r) && t.hasChildren(idx) && !t.canFetchMore(idx))
                tree.expand(r);
        }
        tree.forceLayout();
        if (current !== null && !tree.selectionModel.currentIndex.valid) {
            const row = tree.rowAtIndex(current);
            if (row >= 0) {
                tree.selectionModel.setCurrentIndex(current, ItemSelectionModel.ClearAndSelect);
                tree.positionViewAtRow(row, TableView.Contain);
            }
        }
    }

    // Runs a pass after rows changed height; the tree can be gone by then (its last connection removed).
    function relayoutTree() {
        if (tree && tree.rows > 0)
            tree.forceLayout();
    }

    // The search changed, or the tree changed under it: keep the open branches open, or give
    // the tree back as it was.
    function afterFilter() {
        if (!tree) { // the tree went with its last connection: nothing to give back
            filterOn = false;
            savedExpansion = [];
            return;
        }
        const t = connections.tree;
        tree.forceLayout();
        if (t.filterActive) {
            filterOn = true;
            // Searching only reopens what the filter took out and put back, except for the folders of
            // connections: a connection found in a folded one has to show.
            if (openMatches) {
                openMatches = false;
                for (let r = 0; r < t.rowCount(); ++r) {
                    const top = t.index(r, 0);
                    const key = t.keyOf(top);
                    if (t.data(top, SchemaTreeModel.KindRole) === "connectionFolder" && t.data(top, SchemaTreeModel.FilterMatchesRole) > 0 && !openKeys.includes(key))
                        openKeys = openKeys.concat([key]);
                }
            }
            reopen(openKeys, []);
        } else if (filterOn) {
            filterOn = false;
            lastFilterAnnouncement = "";
            const chain = chainKeys(tree.selectionModel.currentIndex);
            const open = new Set(savedExpansion.concat(chain.slice(0, -1)));
            // Bottom up: collapsing a branch does not move the rows above it.
            for (let r = tree.rows - 1; r >= 0; --r)
                if (tree.isExpanded(r) && !open.has(t.keyOf(tree.index(r, 0))))
                    tree.collapse(r);
            openFolders(); // first: what was open may now be inside one of them
            reopen(savedExpansion, chain);
            savedExpansion = [];
            const current = tree.selectionModel.currentIndex;
            const row = current.valid ? tree.rowAtIndex(current) : -1;
            if (row >= 0)
                tree.positionViewAtRow(row, TableView.Contain);
        }
    }

    // A branch folded or opened by hand while searching.
    function rememberFold(row, folded) {
        if (!filterOn)
            return;
        const key = connections.tree.keyOf(tree.index(row, 0));
        const others = openKeys.filter(k => k !== key);
        openKeys = folded ? others : others.concat([key]);
    }

    // First result: the first node the search matched, not the connection above it.
    function focusFirstResult() {
        if (!tree || tree.rows === 0)
            return;
        const first = connections.tree.firstMatch();
        const row = first.valid ? tree.rowAtIndex(first) : 0;
        tree.forceActiveFocus(Qt.TabFocusReason);
        tree.goTo(row >= 0 ? row : 0);
    }

    // The count changes as the loads of a search end: said once it has settled.
    Timer {
        id: announceTimer

        interval: 400
        onTriggered: {
            const text = root.summaryText();
            if (text !== "" && text !== root.lastFilterAnnouncement) {
                root.lastFilterAnnouncement = text;
                root.announce(text, false);
            }
        }
    }

    Timer {
        id: filterTimer

        interval: 150
        onTriggered: root.applyFilter()
    }

    onFilterScopeChanged: {
        LayoutStore.setValue("treeFilterScope", filterScope);
        filterTimer.stop();
        applyFilter();
    }

    // The last connection went: the box goes with the tree, and so does the search.
    onFilterAvailableChanged: {
        if (!filterAvailable)
            filterInput.text = "";
    }

    Component.onCompleted: refreshMigrations()

    Connections {
        target: root.migrations
        ignoreUnknownSignals: true

        function onCountsChanged() {
            root.refreshMigrations();
        }

        function onConnectionsChanged() {
            root.refreshMigrations();
        }

        function onFolderChanged() {
            root.refreshMigrations();
        }

        function onSettingsChanged() {
            root.refreshMigrations();
        }
    }

    Connections {
        target: root.connections.model

        function onCountChanged() {
            root.refreshMigrations();
        }
    }

    Connections {
        target: root.connections

        function onAnnouncement(text) {
            root.announce(text, false);
        }

        // Later: the dialog that asked for it is still giving the focus back.
        function onFolderSaved(id) {
            Qt.callLater(() => root.selectIndex(root.connections.tree.indexOfFolder(id)));
        }

        function onConnectionMoved(id) {
            Qt.callLater(root.selectId, id);
        }
    }

    Connections {
        target: root.connections.tree

        function onRowsInserted() {
            Qt.callLater(root.openFolders);
        }

        function onRowsAboutToBeMoved(parent, row) {
            const idx = root.connections.tree.index(row, 0, parent);
            if (root.tree && root.connections.tree.data(idx, SchemaTreeModel.KindRole) === "connection")
                root.rememberMoved(idx);
        }

        function onRowsMoved() {
            Qt.callLater(root.openFolders);
            Qt.callLater(root.reopenMoved);
        }

        function onAnnouncement(text, assertive) {
            root.announce(text, assertive);
        }

        // reveal() dropped the search: the box follows.
        function onFilterCleared() {
            filterTimer.stop();
            filterInput.text = "";
        }

        // Polite, once per result: the model also says "changed" when a load finishes under a search.
        function onFilterChanged() {
            Qt.callLater(root.afterFilter);
            announceTimer.restart();
        }

        // Disconnected, or the password prompt was dismissed: show the branch collapsed.
        function onCollapseRequested(index) {
            const row = root.tree ? root.tree.rowAtIndex(index) : -1;
            if (row >= 0 && root.tree.isExpanded(row))
                root.tree.collapseRow(row);
        }

        function onExpandRequested(index) {
            const row = root.tree ? root.tree.rowAtIndex(index) : -1;
            if (row >= 0 && !root.tree.isExpanded(row))
                root.tree.expand(row);
        }

        function onPasswordRequested(id, name, retry) {
            passwordLoader.active = true;
            passwordLoader.item.openFor(id, name, retry);
        }

        function onDataChanged() {
            root.revision++;
        }

        function onModelReset() {
            root.revision++;
            Qt.callLater(root.openFolders);
        }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: Theme.spacing * 2
        spacing: Theme.spacing * 2

        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.spacing

            Heading {
                Layout.fillWidth: true
                level: 2
                text: qsTr("Connections")
            }

            IconButton {
                id: headerNew

                accessibleName: qsTr("New connection")
                shortcutText: root.newShortcut
                iconGlyph: Icons.plus
                onClicked: root.newRequested()
            }

            IconButton {
                id: headerNewFolder

                visible: treeLoader.active // before the first connection there is nothing to put in one
                accessibleName: qsTr("New folder")
                iconGlyph: Icons.folderPlus
                onClicked: root.folderTools().askNew()
            }
        }

        // Load failure, or a failed delete / duplicate / open.
        ColumnLayout {
            id: banner

            readonly property string message: root.connections.errorMessage !== "" ? root.connections.errorMessage : root.connections.model.lastError
            readonly property string detail: root.connections.errorMessage !== "" ? root.connections.errorDetail : root.connections.model.lastErrorDetail

            Layout.fillWidth: true
            visible: message !== ""
            spacing: Theme.spacing

            onMessageChanged: {
                if (message !== "")
                    banner.Accessible.announce(message, Accessible.Assertive);
            }

            // Created when there is something to say: it keeps its text engine off the startup path.
            Loader {
                Layout.fillWidth: true
                active: banner.visible
                sourceComponent: ErrorPanel {
                    title: root.connections.errorMessage !== "" ? qsTr("Something went wrong") : qsTr("Could not load the connections")
                    message: banner.message
                    detail: banner.detail
                }
            }

            RowLayout {
                spacing: Theme.spacing

                QButton {
                    visible: root.connections.errorMessage === ""
                    text: qsTr("Try again")
                    onClicked: root.connections.model.start()
                }

                QButton {
                    visible: root.connections.errorMessage !== ""
                    text: qsTr("Dismiss")
                    onClicked: root.connections.clearError()
                }
            }
        }

        // Loading: shown instead of the empty state so the first frame does not claim "nothing".
        RowLayout {
            Layout.fillWidth: true
            visible: root.connections.model.loading
            spacing: Theme.spacing

            Accessible.role: Accessible.StaticText
            Accessible.name: qsTr("Loading connections…")

            Icon {
                id: spinner

                text: Icons.loaderCircle
                color: Theme.fgMuted

                RotationAnimator on rotation {
                    running: spinner.visible && Theme.animationDuration > 0
                    from: 0
                    to: 360
                    duration: 1000
                    loops: Animation.Infinite
                }
            }

            Text {
                Layout.fillWidth: true
                text: qsTr("Loading connections…")
                font.pointSize: Theme.fontSize
                color: Theme.fgMuted
                wrapMode: Text.WordWrap
            }
        }

        EmptyState {
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: !root.connections.model.loading && !treeLoader.active && root.connections.model.lastError === ""
            iconGlyph: Icons.database
            title: qsTr("No connections yet")
            message: qsTr("Add a connection to browse its tables and run queries.")

            QButton {
                id: newBtn

                Layout.alignment: Qt.AlignHCenter
                text: qsTr("New connection")
                variant: "primary"
                iconGlyph: Icons.plus
                onClicked: root.newRequested()
            }

            QButton {
                Layout.alignment: Qt.AlignHCenter
                text: qsTr("Open SQLite file")
                iconGlyph: Icons.folderOpen
                onClicked: root.openSqliteRequested()
            }
        }

        // The search: the button says what is searched, the field's placeholder repeats it. Tab goes
        // to the button, the field, then the tree.
        ColumnLayout {
            id: filterBox

            Layout.fillWidth: true
            visible: root.filterAvailable
            spacing: Theme.spacing

            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.spacing

                IconButton {
                    id: scopeButton

                    accessibleName: qsTr("Search options")
                    iconGlyph: Icons.listFilter
                    Accessible.description: root.scopeLabel(root.filterScope)
                    Accessible.expandable: true
                    Accessible.expanded: scopeMenu.visible
                    onClicked: scopeMenu.popup(scopeButton, 0, scopeButton.height)
                }

                QTextField {
                    id: filterInput

                    Layout.fillWidth: true
                    accessibleName: qsTr("Search the tree")
                    placeholderText: root.scopeLabel(root.filterScope)
                    Accessible.description: root.scopeLabel(root.filterScope)
                    onTextChanged: {
                        if (text === "") {
                            // Clearing is not typing: show the whole tree at once.
                            filterTimer.stop();
                            root.applyFilter();
                        } else {
                            filterTimer.restart();
                        }
                    }
                    Keys.onEscapePressed: event => {
                        event.accepted = true;
                        if (text !== "")
                            text = "";
                        else if (root.tree)
                            root.tree.forceActiveFocus(Qt.TabFocusReason);
                    }
                    Keys.onReturnPressed: root.focusFirstResult()
                    Keys.onEnterPressed: root.focusFirstResult()
                    Keys.onDownPressed: root.focusFirstResult()
                }

                IconButton {
                    id: clearButton

                    visible: filterInput.text !== ""
                    accessibleName: qsTr("Clear search")
                    iconGlyph: Icons.x
                    focusPolicy: Qt.NoFocus // Esc does it from the keyboard
                    onClicked: {
                        filterInput.text = "";
                        filterInput.forceActiveFocus(Qt.MouseFocusReason);
                    }
                }
            }

            // Visible text as well as an announcement: shown once the search has been applied.
            Text {
                id: summaryLine

                Layout.fillWidth: true
                visible: root.filterSummary !== ""
                text: root.filterSummary
                font.pointSize: Theme.fontSize
                color: Theme.fgMuted
                wrapMode: Text.WordWrap

                Accessible.role: Accessible.StaticText
                Accessible.name: text
            }
        }

        EmptyState {
            id: noMatches

            Layout.fillWidth: true
            Layout.fillHeight: true
            // Any other search keeps the connections in the tree; the line under the box says "0".
            visible: root.filterAvailable && root.connections.tree.filterActive && root.filterScope === SchemaTreeModel.Connections && root.connections.tree.filterCount === 0
            iconGlyph: Icons.search
            title: qsTr("No matches")
            message: qsTr("Nothing in the tree matches. Connect or expand a connection to search more.")

            QButton {
                Layout.alignment: Qt.AlignHCenter
                text: qsTr("Clear search")
                onClicked: {
                    filterInput.text = "";
                    filterInput.forceActiveFocus(Qt.MouseFocusReason);
                }
            }
        }

        // Created when the first connection or folder exists: nothing of the tree (TreeView, delegates)
        // is loaded on the startup path, which only ever shows the empty state.
        Loader {
            id: treeLoader

            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: !noMatches.visible
            active: root.connections.model.count > 0 || root.connections.model.folders.length > 0
            onLoaded: Qt.callLater(root.openFolders)

            sourceComponent: TreeView {
                id: treeView

                // Type-ahead state: what has been typed in the last second.
                property string typed: ""

                anchors.fill: parent
                clip: true
                model: root.connections.tree
                selectionModel: ItemSelectionModel {
                    model: treeView.model
                }
                boundsBehavior: Flickable.StopAtBounds
                activeFocusOnTab: true
                // Everything below is done by hand, so the keys do exactly what UX.md says.
                keyNavigationEnabled: false
                pointerNavigationEnabled: false
                editTriggers: TableView.NoEditTriggers
                columnWidthProvider: () => treeView.width
                onWidthChanged: forceLayout()

                Accessible.role: Accessible.Tree
                Accessible.name: qsTr("Connections")
                Accessible.focusable: true

                function cursorRow() {
                    return selectionModel.currentIndex.valid ? rowAtIndex(selectionModel.currentIndex) : -1;
                }

                function goTo(row) {
                    if (row < 0 || row >= rows)
                        return;
                    selectionModel.setCurrentIndex(index(row, 0), ItemSelectionModel.ClearAndSelect);
                    positionViewAtRow(row, TableView.Contain);
                }

                function roleAt(row, role) {
                    return root.connections.tree.data(index(row, 0), role);
                }

                function parentRow(row) {
                    const d = depth(row);
                    for (let r = row - 1; r >= 0; --r)
                        if (depth(r) < d)
                            return r;
                    return -1;
                }

                function hasChildNodes(row) {
                    return root.connections.tree.hasChildren(index(row, 0));
                }

                // A folder of connections stays as the user leaves it, between sessions too. What is
                // folded during a search is not kept: clearing it gives the tree back as it was.
                function keepFold(row, folded) {
                    if (!root.connections.tree.filterActive && roleAt(row, SchemaTreeModel.KindRole) === "connectionFolder")
                        root.connections.setFolderCollapsed(roleAt(row, SchemaTreeModel.FolderIdRole), folded);
                }

                // Expands and, for a node not loaded yet, asks the model for its children.
                function expandRow(row) {
                    if (isExpanded(row))
                        return;
                    root.rememberFold(row, false);
                    keepFold(row, false);
                    expand(row);
                    const i = index(row, 0);
                    if (root.connections.tree.canFetchMore(i))
                        root.connections.tree.fetchMore(i);
                }

                // Keeps the current node visible: if it was inside the branch, the branch takes it.
                function collapseRow(row) {
                    root.rememberFold(row, true);
                    keepFold(row, true);
                    collapse(row);
                    if (cursorRow() < 0)
                        goTo(row);
                }

                function toggleRow(row) {
                    if (isExpanded(row))
                        collapseRow(row);
                    else
                        expandRow(row);
                }

                function activateRow(row) {
                    const object = root.connections.tree.objectOf(index(row, 0));
                    const migration = root.connections.tree.migrationOf(index(row, 0));
                    if (roleAt(row, SchemaTreeModel.KindRole) === "error")
                        root.connections.tree.retry(index(row, 0));
                    else if (object.openable)
                        root.openDataRequested(object);
                    else if (object.hasDdl)
                        root.showStructureRequested(object);
                    else if (migration.valid)
                        root.openMigrationRequested(migration);
                    else if (hasChildNodes(row))
                        toggleRow(row);
                }

                function typeAhead(ch) {
                    typed += ch;
                    typeTimer.restart();
                    const prefix = typed.toLowerCase();
                    const cur = cursorRow();
                    // Typing on keeps the current node while it still matches.
                    const first = typed.length > 1 ? Math.max(cur, 0) : cur + 1;
                    for (let k = 0; k < rows; ++k) {
                        const r = (first + k) % rows;
                        if (String(roleAt(r, SchemaTreeModel.NameRole)).toLowerCase().startsWith(prefix)) {
                            const kind = roleAt(r, SchemaTreeModel.KindRole);
                            if (kind !== "loading" && kind !== "error" && kind !== "empty") {
                                goTo(r);
                                return;
                            }
                        }
                    }
                }

                function popupAtCurrent() {
                    const idx = selectionModel.currentIndex;
                    if (!idx.valid)
                        return;
                    root.popupMenu(itemAtIndex(idx) ?? treeView, idx);
                }

                onActiveFocusChanged: {
                    if (activeFocus && !selectionModel.currentIndex.valid && rows > 0)
                        goTo(0);
                }

                Keys.onReturnPressed: if (cursorRow() >= 0) activateRow(cursorRow())
                Keys.onEnterPressed: if (cursorRow() >= 0) activateRow(cursorRow())
                Keys.onMenuPressed: popupAtCurrent()
                Keys.onDeletePressed: {
                    const row = cursorRow();
                    if (row >= 0 && roleAt(row, SchemaTreeModel.KindRole) === "connection")
                        root.deleteRequested(roleAt(row, SchemaTreeModel.ConnectionIdRole));
                    else if (row >= 0 && roleAt(row, SchemaTreeModel.KindRole) === "connectionFolder")
                        root.folderTools().askDelete(roleAt(row, SchemaTreeModel.FolderIdRole));
                }
                Keys.onPressed: event => {
                    const row = cursorRow();
                    const page = Math.max(1, Math.floor(height / Theme.controlHeight) - 1);
                    event.accepted = true;
                    switch (event.key) {
                    case Qt.Key_F2:
                        if (row >= 0 && roleAt(row, SchemaTreeModel.KindRole) === "connectionFolder") {
                            root.folderTools().askRename(roleAt(row, SchemaTreeModel.FolderIdRole));
                            return;
                        }
                        break;
                    case Qt.Key_Escape:
                        if (root.dragId !== "") {
                            root.endDrag(false);
                            return;
                        }
                        // Esc drops the search, the way it does in its field.
                        if (root.connections.tree.filterActive) {
                            filterInput.text = "";
                            return;
                        }
                        break;
                    case Qt.Key_Down:
                        goTo(Math.min(row + 1, rows - 1));
                        return;
                    case Qt.Key_Up:
                        goTo(Math.max(row - 1, 0));
                        return;
                    case Qt.Key_PageDown:
                        goTo(Math.min(Math.max(row, 0) + page, rows - 1));
                        return;
                    case Qt.Key_PageUp:
                        goTo(Math.max(row - page, 0));
                        return;
                    case Qt.Key_Home:
                        goTo(0);
                        return;
                    case Qt.Key_End:
                        goTo(rows - 1);
                        return;
                    case Qt.Key_Right:
                        if (row < 0)
                            goTo(0);
                        else if (hasChildNodes(row) && !isExpanded(row))
                            expandRow(row);
                        else if (isExpanded(row) && row + 1 < rows && depth(row + 1) > depth(row))
                            goTo(row + 1);
                        return;
                    case Qt.Key_Left:
                        if (row >= 0 && isExpanded(row))
                            collapseRow(row);
                        else if (row >= 0)
                            goTo(parentRow(row));
                        return;
                    case Qt.Key_F10:
                        if (event.modifiers & Qt.ShiftModifier) {
                            popupAtCurrent();
                            return;
                        }
                        break;
                    case Qt.Key_C:
                        // Copies the technical details of an error row.
                        if ((event.modifiers & Qt.ControlModifier) && row >= 0 && roleAt(row, SchemaTreeModel.KindRole) === "error") {
                            // qmllint disable missing-property
                            itemAtIndex(selectionModel.currentIndex)?.copyDetails();
                            // qmllint enable missing-property
                            return;
                        }
                        break;
                    case Qt.Key_Space:
                        if (typed === "" && row >= 0 && roleAt(row, SchemaTreeModel.KindRole) === "error") {
                            // qmllint disable missing-property
                            itemAtIndex(selectionModel.currentIndex)?.toggleDetails();
                            // qmllint enable missing-property
                            return;
                        }
                        break;
                    }
                    // Printable character without Ctrl/Alt/Meta: type-ahead.
                    if (!(event.modifiers & (Qt.ControlModifier | Qt.AltModifier | Qt.MetaModifier)) && event.text.length === 1 && event.text >= " ") {
                        typeAhead(event.text);
                        return;
                    }
                    event.accepted = false;
                }

                Timer {
                    id: typeTimer

                    interval: 1000
                    onTriggered: treeView.typed = ""
                }

                delegate: ConnectionTreeRow {
                    list: root
                }

                // Drags a connection to a folder, or out of it. On the view and not on the row: a row
                // that scrolls away is recycled. Not with a finger, which scrolls.
                Item {
                    parent: treeView // not the flickable's content item
                    anchors.fill: parent
                    // The handler takes the mouse from the view, so it only sees the presses on a
                    // row that can move: a drag anywhere else scrolls.
                    containmentMask: QtObject {
                        function contains(point: point): bool {
                            if (point.x < 0 || point.y < 0 || point.x >= treeView.width || point.y >= treeView.height || root.connections.model.folders.length === 0)
                                return false;
                            const row = treeView.cellAtPosition(treeView.contentItem.mapFromItem(treeView, point), true).y;
                            return row >= 0 && treeView.roleAt(row, SchemaTreeModel.KindRole) === "connection";
                        }
                    }

                    DragHandler {
                        id: rowDrag

                        target: null
                        acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad | PointerDevice.Stylus
                        grabPermissions: PointerHandler.CanTakeOverFromAnything
                        onCanceled: root.endDrag(false)
                        onActiveChanged: {
                            if (!active) {
                                root.endDrag(true);
                                return;
                            }
                            const row = treeView.cellAtPosition(treeView.contentItem.mapFromItem(null, centroid.scenePressPosition), true).y;
                            if (row < 0 || treeView.roleAt(row, SchemaTreeModel.KindRole) !== "connection")
                                return;
                            treeView.goTo(row);
                            treeView.forceActiveFocus(Qt.MouseFocusReason); // Esc cancels
                            root.dragId = treeView.roleAt(row, SchemaTreeModel.ConnectionIdRole);
                        }
                        onCentroidChanged: {
                            if (active && root.dragId !== "")
                                root.dropFolder = root.dropFolderAt(centroid.scenePosition);
                        }
                    }
                }

                // Near the top or the bottom edge the tree scrolls under the pointer.
                Timer {
                    interval: 50
                    repeat: true
                    running: root.dragId !== ""
                    onTriggered: {
                        const y = rowDrag.centroid.position.y;
                        const step = y < Theme.controlHeight ? -Theme.controlHeight / 2 : y > treeView.height - Theme.controlHeight ? Theme.controlHeight / 2 : 0;
                        treeView.contentY = Math.max(0, Math.min(treeView.contentHeight - treeView.height, treeView.contentY + step));
                        root.dropFolder = root.dropFolderAt(rowDrag.centroid.scenePosition);
                    }
                }

                // What dropping here does, in words, next to the pointer.
                Rectangle {
                    objectName: "dragLabel"
                    parent: treeView
                    visible: root.dragId !== ""
                    x: Math.max(0, Math.min(treeView.width - width, rowDrag.centroid.position.x + Theme.spacing * 2))
                    y: Math.max(0, Math.min(treeView.height - height, rowDrag.centroid.position.y + Theme.spacing * 4))
                    z: 2
                    width: Math.min(treeView.width, dragText.implicitWidth + Theme.spacing * 4)
                    height: dragText.implicitHeight + Theme.spacing * 2
                    radius: Theme.radius
                    color: Theme.bgRaised
                    border.width: Theme.borderWidth
                    border.color: Theme.borderStrong

                    Text {
                        id: dragText

                        anchors.fill: parent
                        anchors.margins: Theme.spacing
                        anchors.leftMargin: Theme.spacing * 2
                        anchors.rightMargin: Theme.spacing * 2
                        text: root.dropFolder === null ? root.currentName : root.dropFolder === "" ? qsTr("Move to the top level") : qsTr("Move to %1").arg(root.connections.tree.data(root.connections.tree.indexOfFolder(root.dropFolder), SchemaTreeModel.NameRole) ?? "")
                        font.pointSize: Theme.fontSize
                        color: Theme.fgDefault
                        elide: Text.ElideRight
                        Accessible.ignored: true // the move is announced once done
                    }
                }

                FocusRing {
                    parent: treeView // not the flickable's content item
                    shown: treeView.activeFocus
                    inset: true
                }
            }
        }
    }

    Loader {
        id: passwordLoader

        active: false
        sourceComponent: PasswordDialog {
            onSubmitted: (id, password) => root.connections.tree.providePassword(id, password)
            onDismissed: id => root.connections.tree.cancelPassword(id)
        }
    }

    // Made on first use, off the startup path.
    Loader {
        id: toolsLoader

        active: false
        sourceComponent: ConnectionFolderTools {
            list: root
        }
    }

    // One option of the search menu: a radio item (exactly one is checked).

    ConnectionScopeMenu {
        id: scopeMenu

        list: root
    }

    ConnectionActionMenu {
        id: actionMenu

        list: root
    }
}
