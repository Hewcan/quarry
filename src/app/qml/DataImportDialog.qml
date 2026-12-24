pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Quarry.Controls

// "Open data file…": the tables found in CSV, TSV and XLSX files, ticked and named, then imported
// into a new SQLite database or into a connection that accepts data files.
QDialog {
    id: root

    required property var connections // ConnectionController

    readonly property alias importer: importer
    readonly property alias list: list
    readonly property alias destinationCombo: destinationCombo
    readonly property alias pathField: pathField
    readonly property alias importButton: importButton
    readonly property alias cancelImportButton: cancelImportButton
    readonly property alias productionDialog: productionDialog
    // 0 = a new database, then importer.destinations.
    readonly property int destinationIndex: Math.max(0, destinationCombo.currentIndex)
    readonly property var destination: destinationIndex > 0 ? importer.destinations[destinationIndex - 1] : null
    // What happened with the last import ("" before).
    property string outcome: ""
    property string activeConnectionId: ""
    // Set once the tables are in: the same files are not imported twice by accident.
    property bool done: false

    // A connection saved for a database this import created.
    signal databaseAdded(string connectionId)

    function openFiles(urls, activeId) {
        if (importer.importing && root.visible) {
            say(qsTr("An import is still running."));
            return;
        }
        outcome = "";
        done = false;
        activeConnectionId = activeId;
        pathField.text = "";
        importer.load(urls);
        open();
        selectActive();
    }

    function selectActive() {
        const i = importer.destinations.findIndex(d => d.id === activeConnectionId);
        destinationCombo.currentIndex = i + 1;
    }

    function say(text) {
        root.contentItem.Accessible.announce(text, Accessible.Polite);
    }

    function startImport() {
        outcome = "";
        const started = destination === null ? importer.importToNewDatabase(pathField.text) : importer.importToConnection(destination.id, "");
        if (started)
            say(qsTr("Importing…"));
        else if (importer.errorMessage !== "")
            say(importer.errorMessage);
    }

    title: qsTr("Open data files")
    accessibleDescription: qsTr("Choose the tables to import and the SQLite database that receives them. The files are only read.")
    width: Math.min(Theme.controlHeight * 24, parent.width - Theme.controlHeight)
    height: Math.min(Theme.controlHeight * 22, parent.height - Theme.controlHeight)

    onOpened: {
        if (destinationCombo.visible)
            destinationCombo.forceActiveFocus(Qt.TabFocusReason);
        else
            pathField.forceActiveFocus(Qt.TabFocusReason);
    }
    onClosed: {
        productionDialog.close();
        importer.cancel();
    }

    DataImportController {
        id: importer

        connections: root.connections

        onLoaded: {
            const problems = loadErrors.map(e => e.file + ": " + e.message);
            root.say([qsTr("%n table(s) found", "", tables.count)].concat(problems).join(". "));
        }
        onDestinationsChanged: {
            if (!importing && !root.done)
                Qt.callLater(root.selectActive);
        }
        onProductionConfirmationRequired: (connectionId, name) => productionDialog.openFor(connectionId, name)
        onImported: (tables, connectionId, created) => {
            root.done = true;
            root.outcome = qsTr("Imported: %1").arg(tables.map(t => qsTr("%1 (%n row(s))", "", t.rows).arg(t.name)).join(", "));
            root.say(root.outcome);
            if (created)
                root.databaseAdded(connectionId);
        }
        onImportFailed: root.say(errorMessage)
        onImportCancelled: {
            root.outcome = qsTr("Import cancelled. Nothing was changed.");
            root.say(root.outcome);
        }
    }

    Loader {
        id: picker

        active: false
        source: "DataImportDatabasePicker.qml"
        onLoaded: {
            item.accepted.connect(() => pathField.text = root.connections.toLocalPath(item.selectedFile));
            item.open();
        }
    }

    ApplyImportDialog {
        id: productionDialog

        onConfirmed: (connectionId, typedName) => {
            if (importer.importToConnection(connectionId, typedName))
                root.say(qsTr("Importing…"));
        }
    }

    contentItem: ColumnLayout {
        spacing: Theme.spacing * 2

        Text {
            Layout.fillWidth: true
            visible: text !== ""
            text: importer.loading ? qsTr("Reading the files…") : importer.importing ? qsTr("Importing… %n row(s)", "", importer.rowsImported) : root.outcome
            font.pointSize: Theme.fontSize
            color: Theme.fgDefault
            wrapMode: Text.WordWrap

            Accessible.role: Accessible.StaticText
            Accessible.name: text
        }

        Repeater {
            model: importer.loadErrors

            delegate: ErrorPanel {
                required property var modelData

                Layout.fillWidth: true
                title: qsTr("Could not read %1").arg(modelData.file)
                message: modelData.message
                detail: modelData.detail
            }
        }

        ListView {
            id: list

            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: importer.tables
            spacing: Theme.spacing * 3
            boundsBehavior: Flickable.StopAtBounds

            Accessible.role: Accessible.List
            Accessible.name: qsTr("Tables found")

            T.ScrollBar.vertical: QScrollBar {
                id: listBar
            }

            delegate: ColumnLayout {
                id: entry

                required property int index
                required property bool include
                required property string tableName
                required property string source
                required property string columnsText
                required property int previewColumns
                required property var previewCells
                required property string previewText

                width: Math.max(0, list.width - listBar.width)
                spacing: Theme.spacing

                // The list follows the keyboard.
                function reveal() {
                    list.positionViewAtIndex(index, ListView.Contain);
                }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: Theme.spacing * 2

                    QCheckBox {
                        Layout.fillWidth: true
                        text: entry.source
                        enabled: !importer.importing
                        checked: entry.include
                        Accessible.name: qsTr("Import %1").arg(entry.source)
                        onToggled: importer.tables.setIncluded(entry.index, checked)
                        onActiveFocusChanged: {
                            if (activeFocus)
                                entry.reveal();
                        }
                    }

                    QTextField {
                        Layout.preferredWidth: Theme.controlHeight * 8
                        accessibleName: qsTr("Table name for %1").arg(entry.source)
                        text: entry.tableName
                        enabled: entry.include && !importer.importing
                        onTextEdited: importer.tables.setTableName(entry.index, text)
                        onActiveFocusChanged: {
                            if (activeFocus)
                                entry.reveal();
                        }
                    }
                }

                Text {
                    Layout.fillWidth: true
                    text: qsTr("Columns: %1").arg(entry.columnsText)
                    font.pointSize: Theme.fontSize
                    color: Theme.fgMuted
                    wrapMode: Text.Wrap

                    Accessible.role: Accessible.StaticText
                    Accessible.name: text
                }

                GridLayout {
                    Layout.fillWidth: true
                    columns: Math.max(1, entry.previewColumns)
                    uniformCellWidths: true
                    columnSpacing: Theme.spacing * 2
                    rowSpacing: 0

                    Accessible.role: Accessible.StaticText
                    Accessible.name: qsTr("Preview: %1").arg(entry.previewText)

                    Repeater {
                        model: entry.previewCells

                        delegate: Text {
                            required property int index
                            required property string modelData

                            Layout.fillWidth: true
                            Layout.preferredWidth: 1
                            text: modelData
                            textFormat: Text.PlainText
                            font.family: Theme.monoFontFamily
                            font.pointSize: Theme.fontSize
                            font.bold: index < entry.previewColumns
                            color: Theme.fgDefault
                            elide: Text.ElideRight
                            maximumLineCount: 1
                        }
                    }
                }
            }
        }

        Heading {
            Layout.fillWidth: true
            level: 3
            text: qsTr("Destination")
        }

        RowLayout {
            Layout.fillWidth: true
            visible: importer.destinations.length > 0
            spacing: Theme.spacing * 2

            QComboBox {
                id: destinationCombo

                Layout.fillWidth: true
                accessibleName: qsTr("Destination")
                enabled: !importer.importing
                model: [qsTr("New SQLite database")].concat(importer.destinations.map(d => d.name))
            }

            ProductionBadge {
                visible: root.destination?.production === true
            }
        }

        RowLayout {
            Layout.fillWidth: true
            visible: root.destination === null
            spacing: Theme.spacing * 2

            QTextField {
                id: pathField

                Layout.fillWidth: true
                accessibleName: qsTr("New database file")
                placeholderText: qsTr("New database file")
                enabled: !importer.importing
            }

            QButton {
                text: qsTr("Choose file…")
                enabled: !importer.importing
                onClicked: {
                    if (picker.item)
                        picker.item.open();
                    else
                        picker.active = true;
                }
            }
        }

        ErrorPanel {
            Layout.fillWidth: true
            visible: importer.errorMessage !== ""
            title: qsTr("The import failed")
            message: importer.errorMessage
            detail: importer.errorDetail
        }

        RowLayout {
            Layout.alignment: Qt.AlignRight
            spacing: Theme.spacing * 2

            QButton {
                text: qsTr("Close")
                onClicked: root.close()
            }

            QButton {
                id: cancelImportButton

                text: qsTr("Cancel import")
                visible: importer.importing
                onClicked: importer.cancel()
            }

            QButton {
                id: importButton

                text: qsTr("Import")
                variant: "primary"
                enabled: importer.tables.ready && !importer.importing && !importer.loading && !root.done && (root.destination !== null || pathField.text.trim() !== "")
                Accessible.description: enabled ? "" : qsTr("Tick at least one table with a name and choose a destination")
                onClicked: root.startImport()
            }
        }
    }
}
