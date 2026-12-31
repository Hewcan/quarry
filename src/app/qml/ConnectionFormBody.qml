pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Quarry.Controls

// The scrolling body of the connection form: the name, the engine fields, the SSH tunnel, the
// color, the history opt-out, and the migrations and AI sections. Split from ConnectionDialog.qml;
// `dialog` is the dialog it belongs to.
Flickable {
    id: flick

    // The ConnectionDialog this part belongs to.
    required property QDialog dialog

    readonly property alias aiForm: aiForm
    readonly property alias colorPicker: colorPicker
    readonly property alias connectByBox: connectByBox
    readonly property alias flick: flick
    readonly property alias folderBox: folderBox
    readonly property alias migrationForm: migrationForm
    readonly property alias nameInput: nameInput
    readonly property alias noHistoryBox: noHistoryBox
    readonly property alias sshBox: sshBox
    readonly property alias sshHostInput: sshHostInput
    readonly property alias sshSecretInput: sshSecretInput
    readonly property alias urlInput: urlInput

    Layout.fillWidth: true
    Layout.fillHeight: true
    // The least the dialog leaves to it before scrolling as a whole.
    Layout.preferredHeight: Theme.controlHeight * 3
    visible: dialog.phase > 0
    contentWidth: width
    contentHeight: form.implicitHeight
    clip: true
    boundsBehavior: Flickable.StopAtBounds

    // Without it the fields below the fold look like they do not exist.
    T.ScrollBar.vertical: QScrollBar {
        id: formBar
    }

    ColumnLayout {
        id: form

        width: flick.width - formBar.width
        spacing: Theme.spacing * 2

        // Phase 1: what the engine needs to connect.
        ColumnLayout {
            Layout.fillWidth: true
            visible: dialog.phase === 1
            spacing: Theme.spacing * 2

        Heading {
            Layout.fillWidth: true
            level: 3
            text: qsTr("Connection")
        }

        ColumnLayout {
            Layout.fillWidth: true
            spacing: Theme.spacing

            Text {
                Layout.fillWidth: true
                text: qsTr("Name *")
                font.pointSize: Theme.fontSize
                color: Theme.fgDefault
            }

            QTextField {
                id: nameInput

                Layout.fillWidth: true
                text: dialog.profileName
                accessibleName: qsTr("Name")
                onTextEdited: {
                    dialog.profileName = text;
                    dialog.edited();
                }
                onEditingFinished: dialog.nameTouched = true
                onAccepted: dialog.submit()

                Accessible.description: [qsTr("Required"), nameError.visible ? nameError.text : ""].filter(s => s !== "").join(". ")
            }

            RowLayout {
                id: nameError

                readonly property string text: qsTr("Enter a name for the connection.")

                Layout.fillWidth: true
                visible: !dialog.nameValid && (dialog.nameTouched || dialog.showFieldErrors)
                spacing: Theme.spacing

                Icon {
                    text: Icons.circleAlert
                    color: Theme.danger
                }

                Text {
                    Layout.fillWidth: true
                    text: nameError.text
                    font.pointSize: Theme.fontSize
                    color: Theme.danger
                    wrapMode: Text.WordWrap
                }
            }
        }

        Text {
            Layout.fillWidth: true
            visible: dialog.newDataFiles
            text: qsTr("The connection starts empty and Quarry keeps its data. Import CSV, TSV or XLSX files with Connection > Open data file…, or drop them on the window: each sheet becomes a table. The files are only read.")
            font.pointSize: Theme.fontSize
            color: Theme.fgMuted
            wrapMode: Text.WordWrap

            Accessible.role: Accessible.StaticText
            Accessible.name: text
        }

        // Connect by host or by URL: only for engines with a server and a port.
        GridLayout {
            id: urlSection

            // Not "form": that is the id of the column all this is in.
            readonly property var server: dialog.connections.form
            property bool touched: false
            readonly property string shownError: touched || dialog.showFieldErrors ? server.urlError : ""
            readonly property string hint: server.byUrl ? qsTr("The server, the port and the database come from the URL. A user and a password in it move to their own fields.") : qsTr("Preview: it follows the server, the port and the database.")
            readonly property string unused: server.unusedUrlParams.length > 0 ? qsTr("Kept with the connection, but Quarry does not use these URL parameters: %1").arg(server.unusedUrlParams.join(", ")) : ""

            Layout.fillWidth: true
            visible: server.urlAvailable && !dialog.newDataFiles
            columns: flick.width < Theme.controlHeight * 16 ? 1 : 2
            columnSpacing: Theme.spacing * 2
            rowSpacing: Theme.spacing * 2

            onShownErrorChanged: {
                if (shownError !== "")
                    dialog.announce(qsTr("URL") + ": " + shownError, false);
            }
            onUnusedChanged: {
                if (unused !== "" && visible)
                    dialog.announce(unused, false);
            }
            // Leaving the dialog or changing the mode starts again without errors in red.
            onVisibleChanged: touched = false

            ColumnLayout {
                Layout.alignment: Qt.AlignTop
                Layout.fillWidth: urlSection.columns === 1
                Layout.preferredWidth: Theme.controlHeight * 5
                spacing: Theme.spacing

                Text {
                    Layout.fillWidth: true
                    text: qsTr("Connect by")
                    font.pointSize: Theme.fontSize
                    color: Theme.fgDefault
                    wrapMode: Text.WordWrap
                }

                QComboBox {
                    id: connectByBox

                    Layout.fillWidth: true
                    accessibleName: qsTr("Connect by")
                    model: [qsTr("Host"), qsTr("URL")]
                    currentIndex: urlSection.server.byUrl ? 1 : 0
                    onModelChanged: currentIndex = Qt.binding(() => urlSection.server.byUrl ? 1 : 0)
                    onActivated: i => {
                        urlSection.touched = false;
                        urlSection.server.byUrl = i === 1;
                        dialog.edited();
                    }
                }
            }

            ColumnLayout {
                Layout.alignment: Qt.AlignTop
                Layout.fillWidth: true
                spacing: Theme.spacing

                Text {
                    Layout.fillWidth: true
                    text: urlSection.server.byUrl ? qsTr("URL *") : qsTr("URL")
                    font.pointSize: Theme.fontSize
                    color: Theme.fgDefault
                }

                QTextField {
                    id: urlInput

                    Layout.fillWidth: true
                    text: urlSection.server.url
                    readOnly: !urlSection.server.byUrl
                    accessibleName: qsTr("URL")
                    inputMethodHints: Qt.ImhUrlCharactersOnly | Qt.ImhNoPredictiveText
                    onTextEdited: {
                        urlSection.server.url = text;
                        dialog.edited();
                    }
                    onEditingFinished: {
                        // Not while the dialog closes: what was typed is being forgotten.
                        if (!dialog.opened || readOnly)
                            return;
                        urlSection.touched = true;
                        urlSection.server.commitUrl();
                    }
                    onAccepted: dialog.submit()

                    Accessible.description: [readOnly ? "" : qsTr("Required"), urlSection.shownError, urlSection.hint, urlSection.unused].filter(s => s !== "").join(". ")
                }

                RowLayout {
                    Layout.fillWidth: true
                    visible: urlSection.shownError !== ""
                    spacing: Theme.spacing

                    Icon {
                        text: Icons.circleAlert
                        color: Theme.danger
                    }

                    Text {
                        Layout.fillWidth: true
                        text: urlSection.shownError
                        font.pointSize: Theme.fontSize
                        color: Theme.danger
                        wrapMode: Text.WordWrap
                    }
                }

                Text {
                    Layout.fillWidth: true
                    text: urlSection.hint
                    font.pointSize: Theme.fontSize
                    color: Theme.fgMuted
                    wrapMode: Text.WordWrap
                }

                Text {
                    Layout.fillWidth: true
                    visible: urlSection.unused !== ""
                    text: urlSection.unused
                    font.pointSize: Theme.fontSize
                    color: Theme.fgDefault
                    wrapMode: Text.WordWrap
                }
            }
        }

        GridLayout {
            Layout.fillWidth: true
            visible: !dialog.newDataFiles
            columns: 2
            columnSpacing: Theme.spacing * 2
            rowSpacing: Theme.spacing * 2

            Repeater {
                model: dialog.connections.form

                delegate: ConnectionFieldDelegate { dialog: root }
            }

        }

        // Password: only for engines that have a secret field.
        ColumnLayout {
            Layout.fillWidth: true
            visible: dialog.connections.form.hasSecret
            spacing: Theme.spacing

            Heading {
                Layout.fillWidth: true
                level: 3
                text: qsTr("Password")
            }

            Text {
                Layout.fillWidth: true
                visible: dialog.passwordNotCopied
                text: qsTr("The password was not copied from the original connection. Enter it again.")
                font.pointSize: Theme.fontSize
                color: Theme.fgDefault
                wrapMode: Text.WordWrap
            }

            QComboBox {
                Layout.fillWidth: true
                accessibleName: qsTr("Password storage")
                model: [qsTr("Save password in the system keychain"), qsTr("Ask every time")]
                currentIndex: dialog.passwordMode === 2 ? 1 : 0
                onModelChanged: currentIndex = Qt.binding(() => dialog.passwordMode === 2 ? 1 : 0)
                onActivated: i => {
                    dialog.passwordMode = i === 1 ? 2 : 1;
                    dialog.edited();
                }
            }

            Text {
                Layout.fillWidth: true
                text: qsTr("Password")
                font.pointSize: Theme.fontSize
                color: Theme.fgDefault
            }

            QTextField {
                Layout.fillWidth: true
                text: dialog.password
                echoMode: TextInput.Password
                accessibleName: qsTr("Password")
                placeholderText: dialog.passwordMode === 2 ? qsTr("Used only to test; never saved") : dialog.editing && !dialog.passwordNotCopied ? qsTr("Leave empty to keep the saved password") : ""
                onTextEdited: {
                    dialog.password = text;
                    dialog.passwordTouched = true;
                    dialog.edited();
                }
                onAccepted: dialog.submit()
            }

            Text {
                Layout.fillWidth: true
                visible: dialog.passwordMode === 2
                text: qsTr("The password is asked for every time you connect. It is never saved.")
                font.pointSize: Theme.fontSize
                color: Theme.fgMuted
                wrapMode: Text.WordWrap
            }
        }

        // After Password so the secret is not buried below the rarely used fields.
        GridLayout {
            Layout.fillWidth: true
            visible: dialog.connections.form.hasAdvanced && !dialog.newDataFiles
            columns: 2
            columnSpacing: Theme.spacing * 2
            rowSpacing: Theme.spacing * 2

            QButton {
                id: advancedToggle

                Layout.columnSpan: 2
                visible: dialog.connections.form.hasAdvanced
                variant: "flat"
                text: qsTr("Advanced options")
                iconGlyph: dialog.advancedOpen ? Icons.chevronDown : Icons.chevronRight
                onClicked: dialog.advancedOpen = !dialog.advancedOpen

                Accessible.expandable: true
                Accessible.expanded: dialog.advancedOpen
            }

            Repeater {
                model: dialog.connections.form

                delegate: ConnectionFieldDelegate {
                    dialog: root
                    advancedSection: true
                }
            }
        }

        // SSH tunnel: only for engines that can go through one.
        ColumnLayout {
            id: sshSection

            readonly property var ssh: dialog.connections.form

            Layout.fillWidth: true
            visible: ssh.sshAvailable
            spacing: Theme.spacing

            Heading {
                Layout.fillWidth: true
                level: 3
                text: qsTr("SSH tunnel")
            }

            QCheckBox {
                id: sshBox

                Layout.fillWidth: true
                text: qsTr("Connect through an SSH tunnel")
                checked: sshSection.ssh.sshEnabled
                onToggled: {
                    sshSection.ssh.sshEnabled = checked;
                    dialog.edited();
                }
            }

            ColumnLayout {
                Layout.fillWidth: true
                visible: sshSection.ssh.sshEnabled
                spacing: Theme.spacing

                Text {
                    Layout.fillWidth: true
                    text: qsTr("The database host and port below are reached from the SSH server. The first time you connect, Quarry asks you to confirm the server's fingerprint.")
                    font.pointSize: Theme.fontSize
                    color: Theme.fgMuted
                    wrapMode: Text.WordWrap
                }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: Theme.spacing * 2

                    ConnectionSshField {
                        id: sshHostInput

                        dialog: root

                        Layout.alignment: Qt.AlignTop
                        label: qsTr("SSH host")
                        value: sshSection.ssh.sshHost
                        error: sshSection.ssh.sshHostError
                        onValueEdited: text => {
                            sshSection.ssh.sshHost = text;
                            dialog.edited();
                        }
                    }

                    ConnectionSshField {
                        dialog: root
                        Layout.alignment: Qt.AlignTop
                        Layout.fillWidth: false
                        Layout.preferredWidth: Theme.controlHeight * 6
                        label: qsTr("SSH port")
                        isRequired: false
                        value: sshSection.ssh.sshPort
                        error: sshSection.ssh.sshPortError
                        inputHints: Qt.ImhDigitsOnly
                        onValueEdited: text => {
                            sshSection.ssh.sshPort = text;
                            dialog.edited();
                        }
                    }
                }

                ConnectionSshField {
                    dialog: root
                    label: qsTr("SSH user")
                    value: sshSection.ssh.sshUser
                    error: sshSection.ssh.sshUserError
                    onValueEdited: text => {
                        sshSection.ssh.sshUser = text;
                        dialog.edited();
                    }
                }

                Text {
                    Layout.fillWidth: true
                    text: qsTr("Authentication")
                    font.pointSize: Theme.fontSize
                    color: Theme.fgDefault
                }

                QComboBox {
                    id: sshAuthBox

                    readonly property var methods: ["password", "key", "agent"]

                    Layout.fillWidth: true
                    accessibleName: qsTr("SSH authentication")
                    model: [qsTr("Password"), qsTr("Private key"), qsTr("SSH agent")]
                    currentIndex: Math.max(0, methods.indexOf(sshSection.ssh.sshAuth))
                    onActivated: i => {
                        sshSection.ssh.sshAuth = methods[i];
                        dialog.sshSecret = "";
                        dialog.sshSecretTouched = false;
                        dialog.edited();
                    }
                }

                ConnectionSshField {
                    dialog: root
                    visible: sshSection.ssh.sshAuth === "key"
                    label: qsTr("Private key file")
                    value: sshSection.ssh.sshKeyPath
                    error: sshSection.ssh.sshKeyPathError
                    browse: true
                    onValueEdited: text => {
                        sshSection.ssh.sshKeyPath = text;
                        dialog.edited();
                    }
                    onBrowseRequested: dialog.pickKey()
                }

                Text {
                    Layout.fillWidth: true
                    visible: sshSection.ssh.sshAuth === "key"
                    text: qsTr("Quarry only remembers where the key file is. It never reads or copies the key.")
                    font.pointSize: Theme.fontSize
                    color: Theme.fgMuted
                    wrapMode: Text.WordWrap
                }

                Text {
                    Layout.fillWidth: true
                    visible: sshSection.ssh.sshAuth === "agent"
                    text: qsTr("Quarry asks your SSH agent to sign in (Pageant or the OpenSSH agent on Windows, SSH_AUTH_SOCK on Linux and macOS). Nothing is stored.")
                    font.pointSize: Theme.fontSize
                    color: Theme.fgMuted
                    wrapMode: Text.WordWrap
                }

                ColumnLayout {
                    Layout.fillWidth: true
                    visible: sshSection.ssh.sshNeedsSecret
                    spacing: Theme.spacing

                    Text {
                        Layout.fillWidth: true
                        visible: dialog.passwordNotCopied && sshSection.ssh.sshSecretMode === 1
                        text: qsTr("The SSH secret was not copied from the original connection. Enter it again.")
                        font.pointSize: Theme.fontSize
                        color: Theme.fgDefault
                        wrapMode: Text.WordWrap
                    }

                    QComboBox {
                        Layout.fillWidth: true
                        accessibleName: qsTr("SSH secret storage")
                        model: [qsTr("Save in the system keychain"), qsTr("Ask every time")]
                        currentIndex: sshSection.ssh.sshSecretMode === 2 ? 1 : 0
                        onModelChanged: currentIndex = Qt.binding(() => sshSection.ssh.sshSecretMode === 2 ? 1 : 0)
                        onActivated: i => {
                            sshSection.ssh.sshSecretMode = i === 1 ? 2 : 1;
                            dialog.edited();
                        }
                    }

                    Text {
                        Layout.fillWidth: true
                        text: sshSection.ssh.sshAuth === "key" ? qsTr("Key passphrase (optional)") : qsTr("SSH password")
                        font.pointSize: Theme.fontSize
                        color: Theme.fgDefault
                    }

                    QTextField {
                        id: sshSecretInput

                        Layout.fillWidth: true
                        text: dialog.sshSecret
                        echoMode: TextInput.Password
                        accessibleName: sshSection.ssh.sshAuth === "key" ? qsTr("Key passphrase") : qsTr("SSH password")
                        placeholderText: sshSection.ssh.sshSecretMode === 2 ? qsTr("Used only to test; never saved") : dialog.editing && !dialog.passwordNotCopied ? qsTr("Leave empty to keep the saved secret") : ""
                        onTextEdited: {
                            dialog.sshSecret = text;
                            dialog.sshSecretTouched = true;
                            dialog.edited();
                        }
                        onAccepted: dialog.submit()
                    }

                    Text {
                        Layout.fillWidth: true
                        visible: sshSection.ssh.sshSecretMode === 2
                        text: qsTr("It is asked for every time you connect. It is never saved.")
                        font.pointSize: Theme.fontSize
                        color: Theme.fgMuted
                        wrapMode: Text.WordWrap
                    }
                }
            }
        }
        } // end of phase 1

        // Phase 2: everything optional.
        ColumnLayout {
            Layout.fillWidth: true
            visible: dialog.phase === 2
            spacing: Theme.spacing * 2

        ColumnLayout {
            Layout.fillWidth: true
            spacing: Theme.spacing

            Heading {
                Layout.fillWidth: true
                level: 3
                text: qsTr("Color")
            }

            ColorPicker {
                id: colorPicker

                Layout.fillWidth: true
                colorIndex: dialog.colorIndex
                onColorPicked: i => {
                    dialog.colorIndex = i;
                    dialog.edited();
                }
            }
        }

        // Folders are created in the connections panel: without any there is nothing to choose.
        ColumnLayout {
            Layout.fillWidth: true
            visible: folderBox.choices.length > 1
            spacing: Theme.spacing

            Heading {
                Layout.fillWidth: true
                level: 3
                text: qsTr("Folder")
            }

            QComboBox {
                id: folderBox

                readonly property var choices: [
                    {
                        "id": "",
                        "name": qsTr("No folder")
                    }
                ].concat(dialog.connections.model.folders)
                readonly property int chosen: Math.max(0, choices.findIndex(f => f.id === dialog.folderId))

                Layout.fillWidth: true
                accessibleName: qsTr("Folder")
                model: choices.map(f => f.name)
                currentIndex: chosen
                onModelChanged: currentIndex = Qt.binding(() => chosen)
                onActivated: i => {
                    dialog.folderId = choices[i].id;
                    dialog.edited();
                }
            }
        }

        ColumnLayout {
            Layout.fillWidth: true
            spacing: Theme.spacing

            Heading {
                Layout.fillWidth: true
                level: 3
                text: qsTr("Production")
            }

            QCheckBox {
                id: productionBox

                Layout.fillWidth: true
                text: qsTr("Production connection")
                checked: dialog.production
                onToggled: {
                    dialog.production = checked;
                    dialog.edited();
                }
            }

            Text {
                Layout.fillWidth: true
                text: qsTr("Shows a PRODUCTION label next to this connection and asks you to type its name before deleting it.")
                font.pointSize: Theme.fontSize
                color: Theme.fgMuted
                wrapMode: Text.WordWrap
            }
        }

        ColumnLayout {
            Layout.fillWidth: true
            spacing: Theme.spacing

            Heading {
                Layout.fillWidth: true
                level: 3
                text: qsTr("Privacy")
            }

            QCheckBox {
                id: noHistoryBox

                Layout.fillWidth: true
                text: qsTr("Don't save query history for this connection")
                checked: !dialog.recordHistory
                onToggled: {
                    dialog.recordHistory = !checked;
                    dialog.edited();
                }
            }

            Text {
                Layout.fillWidth: true
                text: qsTr("The statements you run on this connection are not added to the history. Use it when queries may contain sensitive data.")
                font.pointSize: Theme.fontSize
                color: Theme.fgMuted
                wrapMode: Text.WordWrap
            }
        }

        // H12: project migrations (compared read-only; run only from a migration tab, on
        // request). Only for the connection's own database (SQLite, or a fixed one): a
        // server connection without a database sets them per database, from the tree.
        ColumnLayout {
            Layout.fillWidth: true
            visible: dialog.migrationsShown
            spacing: Theme.spacing

            Heading {
                Layout.fillWidth: true
                level: 3
                text: qsTr("Project migrations")
            }

            MigrationSettingsForm {
                id: migrationForm

                Layout.fillWidth: true
                migrations: dialog.migrations
                connections: dialog.connections
                connectionId: dialog.editingId
                sshAvailable: dialog.connections !== null && dialog.connections.form.sshEnabled
                onSubmitted: dialog.submit()
            }
        }

        // H13: the AI assistant (off by default).
        ColumnLayout {
            Layout.fillWidth: true
            visible: dialog.aiShown
            spacing: Theme.spacing

            Heading {
                Layout.fillWidth: true
                level: 3
                text: qsTr("AI assistant")
            }

            AiConnectionForm {
                id: aiForm

                Layout.fillWidth: true
                ai: dialog.ai
                connectionName: dialog.profileName
                production: dialog.production
            }
        }

        } // end of phase 2
    }
}
