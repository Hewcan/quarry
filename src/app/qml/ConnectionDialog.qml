pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Quarry.Controls

// Create or edit a saved connection. The fields come from the engine (ConnectionController.form),
// so the dialog does not know any engine. Save stays disabled, with the reason written next to
// it, until the name and the required fields are filled in.
QDialog {
    id: root

    required property var connections // ConnectionController

    property string editingId: ""
    property string providerId: ""
    property string profileName: ""
    property int colorIndex: -1
    property bool production: false
    // false = "Don't save query history for this connection" (the privacy opt-out).
    property bool recordHistory: true
    // The Excel/CSV card: a SQLite connection that CSV and Excel files are imported into.
    property bool acceptsDataFiles: false
    property string folderId: "" // "" = the top level
    property int passwordMode: 1 // 1 = keychain, 2 = ask every time
    property string password: ""
    property bool passwordTouched: false
    // The SSH password or key passphrase, typed here; whether it is kept follows
    // connections.form.sshSecretMode.
    property string sshSecret: ""
    property bool sshSecretTouched: false
    property bool advancedOpen: false
    property bool passwordNotCopied: false
    property bool nameTouched: false
    property bool showFieldErrors: false
    // Tracks edits to dialog-local fields (name, password, color, production, history...).
    property bool localDirty: false
    property string saveError: ""
    property string saveDetail: ""
    property bool keychainError: false
    // The last thing sent to the screen reader (tests read it; it is not shown).
    property string lastAnnouncement: ""
    // 0 = select the database engine (new connections only), 1 = the required settings,
    // 2 = the optional ones. The modal keeps one size across all of them.
    property int phase: 0
    // Which card was picked: MySQL and MariaDB are two cards for the same "mysql" provider, and
    // SQLite and Excel/CSV ("datafiles") for "sqlite".
    property string engineCard: ""
    property string engineFilter: ""

    readonly property var catalog: {
        const out = [];
        for (const e of connections.engines) {
            if (e.id === "mysql") {
                out.push({
                    "key": "mysql",
                    "id": "mysql",
                    "name": "MySQL",
                    "mark": "My"
                });
                out.push({
                    "key": "mariadb",
                    "id": "mysql",
                    "name": "MariaDB",
                    "mark": "Ma"
                });
            } else {
                out.push({
                    "key": e.id,
                    "id": e.id,
                    "name": e.name,
                    "mark": e.name.substring(0, 2)
                });
            }
            if (e.id === "sqlite")
                out.push({
                    "key": "datafiles",
                    "id": "sqlite",
                    "name": qsTr("Excel/CSV"),
                    "mark": "XL"
                });
        }
        return out;
    }
    readonly property var shownCatalog: catalog.filter(c => c.name.toLowerCase().includes(engineFilter.trim().toLowerCase()))
    readonly property var tabPhases: editing ? [1, 2] : providerId === "" ? [0] : [0, 1, 2]
    readonly property bool canNext: phase === 0 ? providerId !== "" : phase === 1 ? valid : false
    readonly property bool canFinish: phase > 0 && valid && !aiBlocked && !connections.saving
    readonly property string phaseTitle: phase === 0 ? qsTr("Select database") : phase === 1 ? engineName() : qsTr("Optional")
    readonly property alias searchField: engineStep.searchInput
    readonly property alias backButton: backButton
    readonly property alias nextButton: nextButton
    readonly property alias cardGrid: engineStep.cards

    readonly property bool editing: editingId !== ""
    readonly property bool dirty: localDirty || connections.form.dirty || formBody.migrationForm.dirty || formBody.aiForm.dirty
    readonly property bool nameValid: profileName.trim() !== ""
    // Only the name is asked for: Quarry chooses where the database of the sheets goes.
    readonly property bool newDataFiles: !editing && acceptsDataFiles
    readonly property bool valid: nameValid && providerId !== "" && (newDataFiles || connections.form.valid)
    readonly property bool sshInvalid: connections.form.sshEnabled && (connections.form.sshHostError !== "" || connections.form.sshPortError !== "" || connections.form.sshUserError !== "" || connections.form.sshKeyPathError !== "")
    readonly property string invalidReason: providerId === "" ? qsTr("No database engine is available.") : !nameValid ? qsTr("Enter a name to save.") : connections.form.urlError !== "" ? qsTr("Correct the connection URL to save.") : sshInvalid ? qsTr("Fill in the SSH tunnel settings to save.") : qsTr("Fill in the required fields to save.")
    readonly property alias flick: formBody.flick
    readonly property alias pager: pager
    readonly property alias connectByBox: formBody.connectByBox
    readonly property alias urlField: formBody.urlInput
    readonly property alias nameField: formBody.nameInput
    readonly property alias folderBox: formBody.folderBox
    readonly property alias noHistoryBox: formBody.noHistoryBox
    readonly property alias testButton: testButton
    readonly property alias saveButton: saveButton
    readonly property alias cancelButton: cancelButton
    readonly property alias discardDialog: discardDialog
    readonly property alias testError: testError
    readonly property alias sshCheckBox: formBody.sshBox
    readonly property alias sshHostField: formBody.sshHostInput.input
    readonly property alias sshSecretField: formBody.sshSecretInput

    property int pickRow: -1

    // H12: the project whose migrations this connection's own database holds. Stored locally by
    // MigrationController (never inside the connection itself), with database "". Optional for
    // tests. Hidden when the engine's database field is blank: each database of the server has its
    // own settings then, set from the tree.
    property var migrations: null
    readonly property bool migrationsShown: migrations !== null && !connections.form.databaseBlank
    readonly property alias migrationForm: formBody.migrationForm

    // H13: the AI assistant of this connection (off by default). Stored locally by AiController
    // (quarry.db, never inside the connection itself). Optional for tests; hidden without it.
    property var ai: null
    readonly property bool aiShown: ai !== null
    readonly property bool aiBlocked: aiShown && formBody.aiForm.blocked
    // Why Save waits: the missing fields, or what the AI section asks for first.
    readonly property string holdReason: !valid ? invalidReason : aiBlocked ? formBody.aiForm.blockingReason : ""
    readonly property alias aiForm: formBody.aiForm

    function openFor(id, copied) {
        const d = connections.prepare(id);
        editingId = id;
        // A new connection starts with no engine: the first phase asks for it.
        providerId = id === "" ? "" : (d.providerId ?? "");
        engineCard = d.acceptsDataFiles === true ? "datafiles" : providerId;
        engineFilter = "";
        phase = id === "" ? 0 : 1;
        formBody.flick.contentY = 0;
        profileName = d.name ?? "";
        colorIndex = d.colorIndex ?? -1;
        production = d.production ?? false;
        recordHistory = d.recordHistory ?? true;
        acceptsDataFiles = d.acceptsDataFiles ?? false;
        folderId = d.folderId ?? "";
        passwordMode = d.passwordMode === 2 ? 2 : 1;
        password = "";
        passwordTouched = false;
        sshSecret = "";
        sshSecretTouched = false;
        passwordNotCopied = copied === true;
        advancedOpen = false;
        nameTouched = false;
        showFieldErrors = false;
        localDirty = false;
        saveError = "";
        saveDetail = "";
        keychainError = false;
        testError.expanded = false;
        formBody.migrationForm.load(migrations !== null && id !== "" && copied !== true ? migrations.settingsOf(id, "") : ({}));
        // Asked for only when an existing connection is edited: a new one has nothing stored yet.
        formBody.aiForm.reloadId = ai !== null && id !== "" && copied !== true ? id : "";
        formBody.aiForm.load(formBody.aiForm.reloadId !== "" ? ai.settingsOf(id) : ({}));
        open();
    }

    function draft() {
        return {
            "id": editingId,
            "providerId": providerId,
            "name": profileName,
            "colorIndex": colorIndex,
            "production": production,
            "recordHistory": recordHistory,
            "acceptsDataFiles": providerId === "sqlite" && acceptsDataFiles,
            "folderId": folderId,
            "passwordMode": passwordMode,
            "password": password,
            "passwordTouched": passwordTouched,
            "sshSecret": sshSecret,
            "sshSecretTouched": sshSecretTouched
        };
    }

    function announce(text, assertive) {
        lastAnnouncement = text;
        saveButton.Accessible.announce(text, assertive ? Accessible.Assertive : Accessible.Polite);
    }

    function pickFile(row) {
        pickRow = row;
        pickerLoader.active = true;
        // qmllint disable missing-property
        pickerLoader.item["purpose"] = "database";
        // qmllint enable missing-property
        pickerLoader.item.open();
    }

    // The SSH private key: only its path is kept, the file is never read here.
    function pickKey() {
        pickRow = -1;
        pickerLoader.active = true;
        // qmllint disable missing-property
        pickerLoader.item["purpose"] = "key";
        // qmllint enable missing-property
        pickerLoader.item.open();
    }

    // Any change makes an earlier test result or save error stale and marks the form dirty.
    function edited() {
        localDirty = true;
        connections.resetTest();
        saveError = "";
    }

    function requestClose() {
        if (dirty)
            discardDialog.open();
        else
            close();
    }

    function engineName() {
        for (const c of catalog)
            if (c.key === engineCard)
                return c.name;
        for (const e of connections.engines)
            if (e.id === providerId)
                return e.name;
        return providerId;
    }

    // A card of the first phase: picks the engine and moves on to its settings.
    function pickEngine(card) {
        engineCard = card.key;
        const dataFiles = card.key === "datafiles";
        if (providerId !== card.id || acceptsDataFiles !== dataFiles) {
            providerId = card.id;
            acceptsDataFiles = dataFiles;
            connections.selectEngine(providerId);
            password = "";
            passwordTouched = false;
            sshSecret = "";
            sshSecretTouched = false;
        }
        connections.resetTest();
        saveError = "";
        goTo(1);
    }

    function goTo(p) {
        if (p < (editing ? 1 : 0) || p > 2 || p === phase)
            return;
        if (p > 0 && providerId === "")
            return;
        if (p === 2 && !valid) {
            showFieldErrors = true;
            announce(invalidReason, true);
            return;
        }
        phase = p;
        formBody.flick.contentY = 0;
        Qt.callLater(focusPhase);
        announce(phaseTitle, false);
    }

    function focusPhase() {
        if (phase === 0)
            engineStep.searchInput.forceActiveFocus(Qt.TabFocusReason);
        else if (phase === 1)
            formBody.nameInput.forceActiveFocus(Qt.TabFocusReason);
        else
            formBody.colorPicker.focusCurrent();
    }

    // Enter in a text field: finish, or say what is missing.
    function submit() {
        if (phase > 0)
            trySave();
    }

    function trySave() {
        connections.form.commitUrl();
        if (!valid) {
            nameTouched = true;
            showFieldErrors = true;
            announce(invalidReason, true);
            return;
        }
        if (migrationsShown && formBody.migrationForm.blocked) {
            announce(formBody.migrationForm.blockingMessage(), true);
            return;
        }
        if (aiBlocked) {
            announce(formBody.aiForm.blockingReason, true);
            return;
        }
        connections.save(draft());
    }

    function runTest() {
        showFieldErrors = true;
        connections.form.commitUrl();
        if (!connections.testConnection(draft()))
            announce(connections.form.urlError !== "" ? connections.form.urlError : qsTr("Fix the fields marked as required before testing."), true);
    }

    // Keeps the focused control inside the scrolled areas: the form, then the whole dialog.
    function reveal(item) {
        for (const area of [formBody.flick, pager]) {
            let p = item;
            while (p && p !== area.contentItem)
                p = p.parent;
            if (!p)
                continue;
            const top = item.mapToItem(area.contentItem, 0, 0).y;
            const bottom = top + item.height;
            if (top < area.contentY)
                area.contentY = Math.max(0, top - Theme.spacing);
            else if (bottom > area.contentY + area.height)
                area.contentY = Math.max(0, Math.min(area.contentHeight - area.height, bottom - area.height + Theme.spacing));
        }
    }

    // An error or a hint that appears above the focused control pushes it down.
    function revealFocus() {
        if (visible)
            reveal(pager.Window.activeFocusItem);
    }

    title: root.phaseTitle
    accessibleDescription: qsTr("Fill in the connection details, then test or save the connection.")
    // Confirm before discarding unsaved edits; when clean, Esc closes immediately.
    closePolicy: root.dirty ? T.Popup.NoAutoClose : T.Popup.CloseOnEscape
    // One size for every phase and engine, so the modal never jumps around.
    width: Math.min(Theme.controlHeight * 32, parent.width - Theme.spacing * 4)
    height: Math.min(Theme.controlHeight * 27, parent.height - Theme.spacing * 4)

    onOpened: focusPhase()
    onClosed: {
        if (discardDialog.visible) {
            discardDialog.opener = null;
            discardDialog.close();
        }
        localDirty = false;
        connections.resetTest();
        password = ""; // do not keep the typed passwords around
        sshSecret = "";
        connections.form.discardUrl();
    }

    Connections {
        target: root.connections.form
        enabled: root.visible

        function onUrlPasswordFound(password) {
            root.password = password;
            root.passwordTouched = true;
            root.edited();
            root.announce(qsTr("The password of the URL was moved to the Password field."), false);
        }
    }

    Connections {
        target: root.connections
        enabled: root.visible

        function onConnectionSaved(id) {
            if (root.migrationsShown && root.opened)
                formBody.migrationForm.save(id, "");
            // After the connection exists (a new one has its id only now); its production flag is
            // already in the list, which is what AiController checks.
            if (root.aiShown && root.opened)
                formBody.aiForm.save(id);
            root.close();
        }

        function onSaveFailed(message, detail, keychain) {
            root.saveError = message;
            root.saveDetail = detail;
            root.keychainError = keychain;
            root.announce(message, true);
        }

        function onTestChanged() {
            const c = root.connections;
            if (c.testState === "testing")
                root.announce(qsTr("Testing…"), false);
            else if (c.testState === "success")
                root.announce(c.testMessage, false);
            else if (c.testState === "failed")
                root.announce(qsTr("Connection failed. %1 %2").arg(c.testMessage).arg(c.testHint), true);
        }
    }

    // Created on first use: the platform file dialog is not needed to show the form.
    Loader {
        id: pickerLoader

        // By URL, not as a type: naming FilePicker would load QtQuick.Dialogs with the dialog.
        active: false
        source: "FilePicker.qml"
    }

    Connections {
        target: pickerLoader.item

        function onAccepted() {
            // qmllint disable missing-property
            const path = root.connections.toLocalPath(pickerLoader.item["selectedFile"]);
            // qmllint enable missing-property
            if (root.pickRow < 0)
                root.connections.form.sshKeyPath = path;
            else
                root.connections.form.setValue(root.pickRow, path);
            root.edited();
        }
    }

    Connections {
        target: formBody.flick.Window.window

        function onActiveFocusItemChanged() {
            root.reveal(formBody.flick.Window.window.activeFocusItem);
        }
    }

    Connections {
        target: formBody.flick

        // Later: the layout has not moved the fields yet.
        function onContentHeightChanged() {
            Qt.callLater(root.revealFocus);
        }
    }

    ConfirmActionDialog {
        id: discardDialog

        title: qsTr("Discard unsaved changes?")
        message: qsTr("The changes you made to this connection will be lost.")
        confirmText: qsTr("Discard")
        cancelText: qsTr("Keep editing")
        onConfirmed: {
            discardDialog.opener = null;
            root.close();
        }
    }

    // Scrolls as a whole when the window is too small for the form and the buttons (200% zoom).
    contentItem: Flickable {
        id: pager

        contentWidth: width
        contentHeight: page.height
        clip: true
        interactive: contentHeight > height
        boundsBehavior: Flickable.StopAtBounds
        onContentHeightChanged: Qt.callLater(root.revealFocus)

        T.ScrollBar.vertical: QScrollBar {
            id: pagerBar

            visible: pager.interactive
        }
    }

    ColumnLayout {
        id: page

        parent: pager.contentItem
        width: pager.width - (pager.interactive ? pagerBar.width : 0)
        height: Math.max(pager.height, implicitHeight)
        spacing: Theme.spacing * 2

        Keys.onEscapePressed: event => {
            if (root.dirty) {
                root.requestClose();
                event.accepted = true;
            } else {
                event.accepted = false;
            }
        }

        QTabBar {
            id: tabBar

            Layout.fillWidth: true
            accessibleName: qsTr("Connection steps")
            currentIndex: root.tabPhases.indexOf(root.phase)
            onCurrentIndexChanged: {
                const p = root.tabPhases[currentIndex];
                if (p !== undefined && p !== root.phase)
                    root.goTo(p);
            }

            Repeater {
                model: root.tabPhases

                delegate: QTabButton {
                    required property int modelData

                    text: modelData === 0 ? qsTr("Select database") : modelData === 1 ? root.engineName() : qsTr("Optional")
                    enabled: modelData === 0 || (modelData === 1 ? root.providerId !== "" : root.valid)
                }
            }
        }

        // Phase 0: the engine cards.
        ConnectionEnginePicker {
            id: engineStep

            dialog: root
        }

        ConnectionFormBody {
            id: formBody

            dialog: root
        }

        // The result of Test connection (its button is in the footer), under the form so the
        // modal keeps its size.
        ColumnLayout {
            Layout.fillWidth: true
            // A nested layout fills the height by default, which would take half of the form's.
            Layout.fillHeight: false
            visible: root.phase === 1
            spacing: Theme.spacing

                    RowLayout {
                        Layout.fillWidth: true
                        visible: root.connections.testState === "testing"
                        spacing: Theme.spacing

                        Accessible.role: Accessible.StaticText
                        Accessible.name: qsTr("Testing…")

                        Icon {
                            id: spinner

                            text: Icons.loaderCircle
                            color: Theme.fgMuted

                            RotationAnimator on rotation {
                                running: spinner.visible && Theme.animationDuration > 0
                                from: 0
                                to: 360
                                duration: Theme.spinnerDuration
                                loops: Animation.Infinite
                            }
                        }

                        Text {
                            Layout.fillWidth: true
                            text: qsTr("Testing…")
                            font.pointSize: Theme.fontSize
                            color: Theme.fgMuted
                        }
                    }

                    RowLayout {
                        id: testOk

                        Layout.fillWidth: true
                        visible: root.connections.testState === "success"
                        spacing: Theme.spacing

                        Accessible.role: Accessible.StaticText
                        Accessible.name: root.connections.testMessage

                        Icon {
                            text: Icons.circleCheck
                            color: Theme.success
                        }

                        Text {
                            Layout.fillWidth: true
                            text: root.connections.testMessage
                            font.pointSize: Theme.fontSize
                            color: Theme.fgDefault
                            wrapMode: Text.WordWrap
                        }
                    }

                    ErrorPanel {
                        id: testError

                        Layout.fillWidth: true
                        visible: root.connections.testState === "failed"
                        title: qsTr("Could not connect")
                        message: root.connections.testMessage
                        hint: root.connections.testHint
                        detail: root.connections.testDetail
                    }
        }

        // Save failed: stays visible above the buttons, with the way out for keychain problems.
        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: false
            visible: root.saveError !== ""
            spacing: Theme.spacing

            ErrorPanel {
                Layout.fillWidth: true
                title: qsTr("The connection could not be saved")
                message: root.saveError
                detail: root.saveDetail
            }

            QButton {
                visible: root.keychainError
                text: qsTr("Ask every time instead")
                onClicked: {
                    root.passwordMode = 2;
                    root.connections.form.sshSecretMode = 2;
                    root.saveError = "";
                    root.trySave();
                }
            }
        }

        // One line; with little width, the steps and Finish go below and wrap.
        GridLayout {
            id: footer

            readonly property real stepsWidth: backButton.implicitWidth + nextButton.implicitWidth + saveButton.implicitWidth + cancelButton.implicitWidth + steps.spacing * 3
            readonly property bool narrow: page.width < stepsWidth + testButton.implicitWidth + Theme.controlHeight * 6

            Layout.fillWidth: true
            Layout.fillHeight: false
            columns: narrow ? 1 : 2
            columnSpacing: Theme.spacing * 2
            rowSpacing: Theme.spacing * 2

            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.spacing * 2

                QButton {
                    id: testButton

                    visible: root.phase === 1 && !root.newDataFiles
                    text: qsTr("Test connection")
                    enabled: root.providerId !== "" && root.connections.testState !== "testing"
                    onClicked: root.runTest()
                }

                Text {
                    Layout.fillWidth: true
                    // Empty rather than hidden, to keep the buttons on the right.
                    text: root.phase > 0 ? root.holdReason : ""
                    font.pointSize: Theme.fontSize
                    color: Theme.fgMuted
                    wrapMode: Text.WordWrap

                    Accessible.ignored: text === ""
                }
            }

            Flow {
                id: steps

                Layout.fillWidth: footer.narrow
                Layout.preferredWidth: footer.stepsWidth
                spacing: Theme.spacing * 2

                QButton {
                    id: backButton

                    text: qsTr("Previous")
                    enabled: root.phase > (root.editing ? 1 : 0)
                    onClicked: root.goTo(root.phase - 1)
                }

                QButton {
                    id: nextButton

                    text: qsTr("Next")
                    enabled: root.canNext
                    onClicked: root.goTo(root.phase + 1)
                }

                QButton {
                    id: saveButton

                    text: qsTr("Finish")
                    variant: "primary"
                    enabled: root.canFinish
                    onClicked: root.trySave()

                    Accessible.description: root.holdReason
                }

                QButton {
                    id: cancelButton

                    text: qsTr("Cancel")
                    onClicked: root.requestClose()
                }
            }
        }
    }
}
