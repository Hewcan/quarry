pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Quarry.Controls

// "Dump..." and "Restore..." of a connection (H14, UX.md "Volcado y restauracion"). One dialog, two
// modes: the form, then the same dialog shows the progress, the log and the result. A restore
// writes into the database, so its button stays disabled until the user types a fixed phrase and,
// for a production connection, the name of the database. Esc while a job runs asks whether to stop
// it (the dialog never closes under a running job). The work runs in the DumpRunner; nothing here
// waits for it. Announcements are only the start, the end, a cancellation and an error.
QDialog {
    id: root

    required property var controller // DumpController
    // "dump" | "restore"
    property string mode: "dump"
    property string connectionId: ""
    property string database: ""
    property var info: ({})
    property string startError: ""
    property string lastAnnouncement: ""
    // Rows (into controller.tables) the user ticked, as a map row -> true.
    property var selection: ({})
    readonly property bool isDump: root.mode === "dump"
    readonly property string stateName: root.controller.state
    readonly property bool formShown: root.stateName === "idle"
    readonly property bool busy: root.controller.busy
    readonly property bool isPostgres: root.info.isPostgres === true
    readonly property bool tablesReady: root.controller.tablesState === "ready"
    readonly property bool chooseTables: root.tablesReady && optionsView.tablesBox.checked
    readonly property var selectedRows: Object.keys(root.selection).map(k => Number(k)).sort((a, b) => a - b)
    // What will be dumped: the ticked tables plus, when asked, what they reference.
    readonly property var effectiveRows: !root.chooseTables ? [] : optionsView.refsBox.checked ? root.controller.closureOf(root.selectedRows) : root.selectedRows
    readonly property var visibleRows: root.filterRows(root.controller.tables, optionsView.searchField.text)
    readonly property bool confirmOk: root.isDump || root.controller.restoreConfirmed(root.connectionId, root.database, phraseField.text, nameField.text)
    readonly property bool canSubmit: root.formShown && root.info.supported === true && root.info.needsPassword !== true && optionsView.pathField.text.trim() !== "" && (root.isDump ? (!root.chooseTables || root.selectedRows.length > 0) : root.confirmOk)
    // Why the action button is off, from the real cause; "" when it is on.
    readonly property string disabledReason: {
        if (root.canSubmit)
            return "";
        if (root.info.supported !== true)
            return root.info.reason ?? qsTr("This connection cannot be used here.");
        if (root.info.needsPassword === true)
            return qsTr("Enter the password of the connection first.");
        if (optionsView.pathField.text.trim() === "")
            return root.isDump ? qsTr("Choose a file to write.") : qsTr("Choose the file to restore from.");
        if (root.isDump)
            return qsTr("Tick at least one table, or untick “Choose the tables to dump”.");
        return qsTr("Type the confirmation to restore.");
    }
    readonly property alias passwordButton: optionsView.passwordBtn
    readonly property alias contentCombo: optionsView.contentCombo
    readonly property alias formatCombo: optionsView.formatCombo
    readonly property alias schemasField: optionsView.schemasField
    readonly property alias ownershipBox: optionsView.ownershipBox
    readonly property alias tablesBox: optionsView.tablesBox
    readonly property alias searchField: optionsView.searchField
    readonly property alias tableList: optionsView.tableList
    readonly property alias refsBox: optionsView.refsBox
    readonly property alias selectAllButton: optionsView.selectAllBtn
    readonly property alias clearButton: optionsView.clearBtn
    readonly property alias pathField: optionsView.pathField
    readonly property alias browseButton: optionsView.browseBtn
    readonly property alias phraseField: optionsView.phraseInput.field
    readonly property alias nameField: optionsView.nameInput.field
    readonly property alias actionButton: buttonRow.actionBtn
    readonly property alias cancelButton: buttonRow.cancelBtn
    readonly property alias stopButton: buttonRow.stopBtn
    readonly property alias closeButton: buttonRow.closeBtn
    readonly property alias backButton: buttonRow.backBtn
    readonly property alias folderButton: buttonRow.folderBtn
    readonly property alias copyLogButton: buttonRow.copyLogBtn
    readonly property alias replaceDialog: replaceDialog
    readonly property alias stopDialog: stopDialog
    readonly property alias errorPanel: progressView.failure
    readonly property alias progressLabel: progressView.progressText
    readonly property alias progressBar: progressView.bar
    readonly property alias logList: progressView.logList
    readonly property alias flick: optionsView.flick
    readonly property alias picker: pickerLoader

    function filterRows(tables, text) {
        const needle = text.trim().toLowerCase();
        const out = [];
        for (let i = 0; i < tables.length; ++i)
            if (needle === "" || tables[i].label.toLowerCase().includes(needle))
                out.push(i);
        return out;
    }

    function announce(text, assertive) {
        lastAnnouncement = text;
        body.Accessible.announce(text, assertive ? Accessible.Assertive : Accessible.Polite);
    }

    Connections {
        target: root.controller

        // The password is in memory now: Dump is possible.
        function onPasswordProvided(id) {
            if (id === root.connectionId)
                root.info = root.controller.infoFor(root.connectionId, root.database);
        }
    }

    // Opens the form for a connection (and database, "" = its own). `what`: "dump" or "restore".
    function openFor(what, id, db) {
        if (controller.busy) {
            // A job is running: show it, whatever was asked for.
            mode = controller.mode;
            open();
            return;
        }
        mode = what;
        connectionId = id;
        database = db ?? "";
        controller.reset();
        info = controller.infoFor(id, database);
        startError = "";
        selection = ({});
        optionsView.searchField.text = "";
        optionsView.shownTimer.stop();
        optionsView.tablesBox.checked = false;
        optionsView.refsBox.checked = true;
        optionsView.contentCombo.currentIndex = 0;
        optionsView.formatCombo.currentIndex = 0;
        optionsView.schemasField.text = "";
        optionsView.ownershipBox.checked = false;
        phraseField.text = "";
        nameField.text = "";
        optionsView.pathField.text = isDump ? controller.defaultPath(id, database, false) : "";
        if (isDump && info.supported === true)
            controller.loadTables(id, database);
        else
            controller.clearTables();
        open();
        // Ask now, not after the form is filled; the notice and its button stay if it is dismissed.
        if (info.supported === true && info.needsPassword === true)
            controller.requestPassword(id);
    }

    function toggleRow(row) {
        const next = Object.assign({}, selection);
        if (next[row])
            delete next[row];
        else
            next[row] = true;
        selection = next;
    }

    function setAll(on) {
        const next = {};
        if (on) {
            Object.assign(next, selection);
            for (const r of visibleRows)
                next[r] = true;
        } else {
            Object.assign(next, selection);
            for (const r of visibleRows)
                delete next[r];
        }
        selection = next;
    }

    function submit() {
        startError = "";
        if (!root.canSubmit)
            return;
        const path = optionsView.pathField.text.trim();
        if (isDump && controller.fileExists(path)) {
            replaceDialog.message = qsTr("“%1” already exists. The old file is only replaced when the dump finishes without errors.").arg(path);
            replaceDialog.open();
        } else {
            begin();
        }
    }

    function begin() {
        let error = "";
        if (isDump) {
            error = controller.startDump({
                connectionId: connectionId,
                database: database,
                content: ["both", "schema", "data"][optionsView.contentCombo.currentIndex] ?? "both",
                format: isPostgres && optionsView.formatCombo.currentIndex === 1 ? "custom" : "plain",
                schemas: isPostgres ? optionsView.schemasField.text.split(",").map(s => s.trim()).filter(s => s !== "") : [],
                tables: chooseTables ? selectedRows : [],
                includeReferenced: optionsView.refsBox.checked,
                includeOwnership: optionsView.ownershipBox.checked,
                filePath: optionsView.pathField.text
            });
        } else {
            error = controller.startRestore({
                connectionId: connectionId,
                database: database,
                filePath: optionsView.pathField.text,
                phrase: phraseField.text,
                typedName: nameField.text
            });
        }
        startError = error;
        if (error !== "") {
            announce(error, true);
            return;
        }
        Qt.callLater(root.focusProgress);
    }

    function focusProgress() {
        if (root.busy)
            buttonRow.stopBtn.forceActiveFocus(Qt.TabFocusReason);
    }

    // Esc or the close key while a job runs: asks, never closes by itself.
    function askStop() {
        if (root.busy && !root.controller.cancelling)
            stopDialog.open();
    }

    function reveal(item) {
        if (!item)
            return;
        let inside = false;
        for (let p = item; p; p = p.parent)
            if (p === optionsView.flick.contentItem) {
                inside = true;
                break;
            }
        if (!inside)
            return;
        const top = item.mapToItem(optionsView.flick.contentItem, 0, 0).y;
        const bottom = top + item.height;
        if (top < optionsView.flick.contentY)
            optionsView.flick.contentY = Math.max(0, top - Theme.spacing);
        else if (bottom > optionsView.flick.contentY + optionsView.flick.height)
            optionsView.flick.contentY = Math.min(optionsView.flick.contentHeight - optionsView.flick.height, bottom - optionsView.flick.height + Theme.spacing);
    }

    function chooseFile() {
        pickerLoader.active = true;
        const picker = pickerLoader.item;
        picker.restoring = !isDump;
        const custom = isDump && isPostgres && optionsView.formatCombo.currentIndex === 1;
        picker.nameFilters = isDump ? [custom ? qsTr("PostgreSQL archives (*.dump)") : qsTr("SQL scripts (*.sql)"), qsTr("All files (*)")] : [qsTr("SQL scripts and archives (*.sql *.dump)"), qsTr("All files (*)")];
        picker.defaultSuffix = custom ? "dump" : "sql";
        picker.currentFolder = controller.folderUrl(optionsView.pathField.text);
        if (isDump)
            picker.selectedFile = controller.fileUrl(optionsView.pathField.text);
        picker.open();
    }

    title: isDump ? qsTr("Dump database") : qsTr("Restore database")
    width: Math.min(implicitWidth, parent.width - Theme.controlHeight)
    // While it runs, Esc asks to stop it (see body) instead of closing.
    closePolicy: root.busy ? T.Popup.NoAutoClose : T.Popup.CloseOnEscape

    onOpened: {
        if (root.formShown)
            (root.info.supported === true ? pathField : buttonRow.cancelBtn).forceActiveFocus(Qt.TabFocusReason);
    }
    onClosed: {
        optionsView.shownTimer.stop();
        controller.clearTables();
        if (root.busy)
            controller.cancel();
    }

    Connections {
        target: root.controller

        function onAnnouncement(text, assertive) {
            root.announce(text, assertive);
        }

        function onStateChanged() {
            if (!root.busy && stopDialog.visible) {
                stopDialog.opener = null;
                stopDialog.close();
            }
            if (!root.visible)
                return;
            Qt.callLater(() => {
                if (root.stateName === "done")
                    buttonRow.closeBtn.forceActiveFocus(Qt.TabFocusReason);
                else if (root.stateName === "failed" || root.stateName === "cancelled")
                    buttonRow.backBtn.forceActiveFocus(Qt.TabFocusReason);
                else if (root.busy)
                    root.focusProgress();
            });
        }

        // The list may arrive after the user started choosing.
        function onTablesChanged() {
            if (root.controller.tablesState !== "ready")
                root.selection = ({});
        }
    }

    Connections {
        target: optionsView.flick.Window.window

        function onActiveFocusItemChanged() {
            root.reveal(optionsView.flick.Window.window.activeFocusItem);
        }
    }

    Loader {
        id: pickerLoader

        active: false
        source: "DumpFilePicker.qml"
    }

    Connections {
        target: pickerLoader.item

        function onAccepted() {
            // qmllint disable missing-property
            optionsView.pathField.text = root.controller.toLocalPath(pickerLoader.item["selectedFile"]);
            // qmllint enable missing-property
            optionsView.pathField.forceActiveFocus(Qt.TabFocusReason);
        }
    }

    ConfirmActionDialog {
        id: replaceDialog

        title: qsTr("Replace file?")
        confirmText: qsTr("Replace")
        onConfirmed: root.begin()
    }

    ConfirmActionDialog {
        id: stopDialog

        title: root.isDump ? qsTr("Stop the dump?") : qsTr("Stop the restore?")
        message: root.isDump ? qsTr("The dump is cancelled and no file is written.") : qsTr("The restore is cancelled and the database is rolled back to how it was, when the engine allows it.")
        confirmText: root.isDump ? qsTr("Cancel dump") : qsTr("Cancel restore")
        cancelText: qsTr("Keep running")
        onConfirmed: root.controller.cancel()
    }

    contentItem: ColumnLayout {
        id: body

        spacing: Theme.spacing * 2

        Keys.onEscapePressed: event => {
            if (root.busy) {
                root.askStop();
                event.accepted = true;
            } else {
                event.accepted = false;
            }
        }

        // ---- the form -----------------------------------------------------------------------

        DumpOptionsForm {
            id: optionsView

            dialog: root
        }

        // ---- progress, log and result ----------------------------------------------------------

        DumpProgress {
            id: progressView

            dialog: root
        }

        // ---- buttons --------------------------------------------------------------------------

        DumpFooter {
            id: buttonRow

            dialog: root
        }
    }
}
