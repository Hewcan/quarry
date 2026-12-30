pragma ComponentBehavior: Bound
import QtQuick
import QtQml
import Quarry.Controls

// The dialogs, confirmations and pickers of the application window. Each one is a Loader that
// creates it when it is first opened (see MainWindow.showOverlay). Split from MainWindow.qml;
// `shell` is the window they act on.
Item {
    id: root

    required property Item shell

    // The window's parts the dialogs use, under the names they have in MainWindow.
    readonly property var aiCtl: shell.ai
    readonly property var completionCtl: shell.completion
    readonly property var connectionsCtl: shell.connections
    readonly property var dumpCtl: shell.dumper
    readonly property var editorArea: shell.editorArea
    readonly property var exportCtl: shell.exporter
    readonly property var historyModel: shell.historyModel
    readonly property var migrationsCtl: shell.migrations
    readonly property var queryCtl: shell.queries

    // What MainWindow reads of each overlay.
    readonly property alias paletteLoader: paletteLoader
    readonly property alias settingsLoader: settingsLoader
    readonly property alias updateLoader: updateLoader
    readonly property alias aboutLoader: aboutLoader
    readonly property alias connectionLoader: connectionLoader
    readonly property alias deleteLoader: deleteLoader
    readonly property alias importLoader: importLoader
    readonly property alias dataImportLoader: dataImportLoader
    readonly property alias dataPickerLoader: dataPickerLoader
    readonly property alias closeTabLoader: closeTabLoader
    readonly property alias savePickerLoader: savePickerLoader
    readonly property alias saveConflictLoader: saveConflictLoader
    readonly property alias confirmRunLoader: confirmRunLoader
    readonly property alias variablesLoader: variablesLoader
    readonly property alias confirmAnalyzeLoader: confirmAnalyzeLoader
    readonly property alias migrationSettingsLoader: migrationSettingsLoader
    readonly property alias migrationConfirmLoader: migrationConfirmLoader
    readonly property alias migrationRunningLoader: migrationRunningLoader
    readonly property alias previewLoader: previewLoader
    readonly property alias applyConfirmLoader: applyConfirmLoader
    readonly property alias exportLoader: exportLoader
    readonly property alias dumpLoader: dumpLoader
    readonly property alias sessionsLoader: sessionsLoader
    readonly property alias discardLoader: discardLoader
    readonly property alias historyOptOutLoader: historyOptOutLoader
    readonly property alias queryPasswordLoader: queryPasswordLoader
    readonly property alias dumpPasswordLoader: dumpPasswordLoader
    readonly property alias sshSecretLoader: sshSecretLoader
    readonly property alias hostKeyLoader: hostKeyLoader
    readonly property alias pickerLoader: pickerLoader
    readonly property alias sqlPickerLoader: sqlPickerLoader
    readonly property alias modConsoleLoader: modConsoleLoader
    readonly property alias modPermissionLoader: modPermissionLoader
    readonly property alias tableEditorLoader: tableEditorLoader

    // "New table…" and "Edit table…" (H31).
    Loader {
        id: tableEditorLoader

        active: false
        sourceComponent: TableEditorDialog {
            connections: connectionsCtl
            onTableSaved: (connectionId, parts, before) => shell.tableSaved(connectionId, parts, before)
        }
    }

    // The mods console and the question it asks before a mod runs: built when first used.
    Loader {
        id: modConsoleLoader

        active: false
        sourceComponent: ModConsole {
            mods: shell.mods
        }
    }

    Loader {
        id: modPermissionLoader

        active: false
        sourceComponent: ModPermissionDialog {
            onActivationConfirmed: modId => shell.mods.confirmActivation(modId)
        }
    }

    Loader {
        id: paletteLoader

        active: false
        sourceComponent: CommandPalette {
            completion: completionCtl
            // The tables of the connection of the current tab.
            connectionId: editorArea.currentView?.connectionId ?? ""
            onObjectChosen: (id, parts) => shell.revealObject(id, parts)
        }
    }

    Loader {
        id: settingsLoader

        active: false
        sourceComponent: SettingsDialog {
            completion: completionCtl
            ai: aiCtl
            dump: dumpCtl
        }
    }

    // The startup check runs a few seconds after the providers are up, and only tells the user when
    // there is something to do: a newer release opens the dialog with "Update now" / "Later".
    Timer {
        interval: 5000
        running: connectionsCtl.started
        onTriggered: UpdateChecker.startupCheck()
    }

    Connections {
        target: UpdateChecker

        function onPromptRequested() {
            if (!updateLoader.item?.visible)
                shell.showOverlay(updateLoader);
        }
    }

    Loader {
        id: updateLoader

        active: false
        sourceComponent: UpdateDialog {}
    }

    // Created when it is first opened: nothing about it is needed at startup.
    Loader {
        id: aboutLoader

        active: false
        sourceComponent: AboutDialog {}
    }

    Loader {
        id: connectionLoader

        active: false
        sourceComponent: ConnectionDialog {
            connections: connectionsCtl
            migrations: migrationsCtl
            ai: aiCtl
        }
    }

    Loader {
        id: deleteLoader

        active: false
        sourceComponent: DeleteConnectionDialog {
            onDeleteConfirmed: id => connectionsCtl.remove(id)
        }
    }

    // "Import connections…": kept once made, an import goes on if the dialog is closed.
    Loader {
        id: importLoader

        active: false
        sourceComponent: ImportConnectionsDialog {
            connections: connectionsCtl
        }
    }

    // "Open data file…": kept once made, like the import above.
    Loader {
        id: dataImportLoader

        active: false
        sourceComponent: DataImportDialog {
            connections: connectionsCtl
            onConnectionAdded: id => shell.sidebar.selectId(id)
        }
    }

    Loader {
        id: dataPickerLoader

        active: false
        source: "DataFilePicker.qml"
    }

    Connections {
        target: dataPickerLoader.item

        function onAccepted() {
            // qmllint disable missing-property
            shell.openDataFiles(dataPickerLoader.item["selectedFiles"]);
            // qmllint enable missing-property
        }
    }

    Loader {
        id: savePickerLoader

        active: false
        source: "SqlSavePicker.qml"
    }

    Connections {
        target: savePickerLoader.item

        function onAccepted() {
            // qmllint disable missing-property
            const row = shell.rowOfTab(savePickerLoader.item["tabId"]);
            if (row >= 0)
                shell.editorTabs.saveTabAs(row, savePickerLoader.item["selectedFile"]);
            // qmllint enable missing-property
        }
    }

    Loader {
        id: saveConflictLoader

        active: false
        sourceComponent: SaveConflictDialog {
            onOverwriteConfirmed: tabId => {
                const row = shell.rowOfTab(tabId);
                if (row >= 0)
                    shell.editorTabs.saveTab(row, true);
            }
        }
    }

    Loader {
        id: closeTabLoader

        active: false
        sourceComponent: CloseTabDialog {
            onCloseConfirmed: tabId => shell.closeQueryNow(tabId)
        }
    }

    Loader {
        id: confirmRunLoader

        active: false
        sourceComponent: ConfirmRunDialog {
            onConfirmed: tabId => queryCtl.confirm(tabId)
            onDeclined: tabId => queryCtl.decline(tabId)
        }
    }

    Loader {
        id: variablesLoader

        active: false
        sourceComponent: VariablesDialog {
            onSubmitted: (tabId, values) => queryCtl.provideVariables(tabId, values)
            onDeclined: tabId => queryCtl.declineVariables(tabId)
        }
    }

    Loader {
        id: confirmAnalyzeLoader

        active: false
        sourceComponent: ConfirmAnalyzeDialog {
            onConfirmed: tabId => queryCtl.confirm(tabId)
            onDeclined: tabId => queryCtl.decline(tabId)
        }
    }

    Loader {
        id: migrationSettingsLoader

        active: false
        sourceComponent: MigrationSettingsDialog {
            migrations: migrationsCtl
            connections: connectionsCtl
        }
    }

    Loader {
        id: migrationConfirmLoader

        active: false
        sourceComponent: MigrationConfirmDialog {
            onConfirmed: (connectionId, database, name) => migrationsCtl.confirm(connectionId, database, name)
            onDeclined: (connectionId, database, name) => migrationsCtl.decline(connectionId, database, name)
        }
    }

    // Closing a migration tab (or the app) while it runs stops it: asked first.
    Loader {
        id: migrationRunningLoader

        active: false
        sourceComponent: ConfirmActionDialog {
            property string after: "close"
            property string tabId: ""
            property string connectionId: ""
            property string database: ""
            property string migrationName: ""

            function openFor(when, id, connection, db, name) {
                after = when;
                tabId = id;
                connectionId = connection;
                database = db;
                migrationName = name;
                title = qsTr("A migration is running");
                message = qsTr("A migration is running. If you continue it is stopped, and the database may be left half migrated.");
                confirmText = when === "quit" ? qsTr("Stop it and quit") : qsTr("Stop it and close the tab");
                cancelText = qsTr("Keep it running");
                open();
            }

            onConfirmed: {
                if (after === "quit") {
                    migrationsCtl.cancelAll();
                    Qt.callLater(() => shell.Window.window.close());
                } else {
                    migrationsCtl.cancel(connectionId, database, migrationName);
                    shell.closeQueryNow(tabId);
                }
            }
        }
    }

    Loader {
        id: previewLoader

        active: false
        sourceComponent: PreviewSqlDialog {
            onSaveRequested: tabId => queryCtl.apply(tabId)
        }
    }

    Loader {
        id: applyConfirmLoader

        active: false
        sourceComponent: ApplyConfirmDialog {
            onConfirmed: (tabId, typedName) => queryCtl.confirmApply(tabId, typedName)
            onDeclined: tabId => queryCtl.declineApply(tabId)
        }
    }

    Loader {
        id: exportLoader

        active: false
        sourceComponent: ExportDialog {
            controller: exportCtl
        }
    }

    Loader {
        id: dumpLoader

        active: false
        sourceComponent: DumpDialog {
            controller: dumpCtl
        }
    }

    Loader {
        id: sessionsLoader

        active: false
        sourceComponent: SessionsDialog {
            controller: shell.serverSessions
        }
    }

    Loader {
        id: discardLoader

        active: false
        sourceComponent: DiscardChangesDialog {
            onDiscardConfirmed: (action, tabId) => shell.runDiscard(action, tabId)
        }
    }

    // The privacy question after "Don't save query history" was turned on for a connection.
    Loader {
        id: historyOptOutLoader

        active: false
        sourceComponent: ConfirmActionDialog {
            property string connectionId: ""

            function openFor(id, name) {
                connectionId = id;
                title = qsTr("Query history");
                message = qsTr("“%1” no longer saves query history. Delete the history it already has too?").arg(name);
                confirmText = qsTr("Delete history");
                cancelText = qsTr("Keep history");
                open();
            }

            onConfirmed: historyModel.clearConnection(connectionId)
        }
    }

    // The password of an "Ask every time" connection, asked on the first run of a tab.
    Loader {
        id: queryPasswordLoader

        active: false
        sourceComponent: PasswordDialog {
            onSubmitted: (id, password) => queryCtl.providePassword(id, password)
            onDismissed: id => queryCtl.cancelPassword(id)
        }
    }

    // The password of an "Ask every time" connection, asked by the dump and restore dialog.
    Loader {
        id: dumpPasswordLoader

        active: false
        sourceComponent: PasswordDialog {
            onSubmitted: (id, password) => dumpCtl.providePassword(id, password)
        }
    }

    // The SSH tunnel's secret ("Ask every time") and the server's fingerprint.
    Loader {
        id: sshSecretLoader

        active: false
        sourceComponent: PasswordDialog {
            onSubmitted: (id, secret) => connectionsCtl.preflight.provideSecret(id, secret)
            onDismissed: id => connectionsCtl.preflight.cancelSecret(id)
        }
    }

    Loader {
        id: hostKeyLoader

        active: false
        sourceComponent: HostKeyDialog {
            onTrusted: remember => connectionsCtl.preflight.trustHostKey(remember)
            onDeclined: connectionsCtl.preflight.cancelHostKey()
        }
    }

    Connections {
        target: connectionsCtl.preflight

        function onSecretRequested(connectionId, name, passphrase, retry) {
            shell.askSshSecret(connectionId, name, passphrase, retry);
        }

        function onHostKeyRequested(host, port, keyType, fingerprint) {
            shell.askHostKey(host, port, keyType, fingerprint);
        }

        function onHostKeyMismatch(host, port, keyType, known, received) {
            shell.showHostKeyChanged(host, port, keyType, known, received);
        }
    }

    // "Open SQLite file": the platform file dialog, created on first use.
    Loader {
        id: pickerLoader

        // By URL, not as a type: naming FilePicker here would load QtQuick.Dialogs at startup.
        active: false
        source: "FilePicker.qml"
    }

    Loader {
        id: sqlPickerLoader

        active: false
        source: "SqlFilePicker.qml"
    }

    Connections {
        target: sqlPickerLoader.item

        function onAccepted() {
            // qmllint disable missing-property
            shell.openSqlFiles(sqlPickerLoader.item["selectedFiles"]);
            // qmllint enable missing-property
        }
    }

    Connections {
        target: pickerLoader.item

        function onAccepted() {
            // qmllint disable missing-property
            connectionsCtl.openSqliteFile(pickerLoader.item["selectedFile"]);
            // qmllint enable missing-property
        }
    }

    // Idle preload, so the first Ctrl+K or Ctrl+, opens within a frame.
    Timer {
        interval: 1500
        running: true
        onTriggered: {
            paletteLoader.active = true;
            settingsLoader.active = true;
        }
    }
}
