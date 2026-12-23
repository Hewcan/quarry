pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Quarry.Controls

// "Import connections…": the connections of another client, chosen with check boxes. It starts
// with the default file; "Choose file…" reads another one.
QDialog {
    id: root

    required property var connections // ConnectionController
    readonly property alias importer: importer
    readonly property alias list: list
    readonly property alias importButton: importButton
    // Which rows are ticked, by index.
    property var ticked: ({})
    property int tickedCount: 0
    property string path: ""
    // What happened with the last import ("" before).
    property string outcome: ""

    function openImport() {
        outcome = "";
        open();
        read(importer.defaultPath());
    }

    function read(file) {
        path = file;
        outcome = "";
        importer.load(file);
    }

    function tick(index, on) {
        const next = Object.assign({}, ticked);
        if (on)
            next[index] = true;
        else
            delete next[index];
        ticked = next;
        tickedCount = Object.keys(next).length;
    }

    function say(text) {
        root.contentItem.Accessible.announce(text, Accessible.Polite);
    }

    title: qsTr("Import connections")
    accessibleDescription: qsTr("Choose the DBeaver connections to copy. Saved passwords go to the system keychain.")
    width: Math.min(Theme.controlHeight * 22, parent.width - Theme.controlHeight)
    height: Math.min(Theme.controlHeight * 18, parent.height - Theme.controlHeight)

    onOpened: chooseButton.forceActiveFocus(Qt.TabFocusReason)

    ImportController {
        id: importer

        connections: root.connections

        onRowsChanged: {
            // New ones are ticked; the ones already saved and the ones Quarry cannot open are not.
            const next = {};
            rows.forEach((row, i) => {
                if (row.supported && !row.exists)
                    next[i] = true;
            });
            root.ticked = next;
            root.tickedCount = Object.keys(next).length;
            root.say(errorMessage !== "" ? errorMessage : qsTr("%n connection(s) found", "", rows.length));
        }
        onImported: (count, askLater) => {
            root.outcome = qsTr("%n connection(s) imported.", "", count) + (askLater > 0 ? " " + qsTr("The keychain did not take some passwords: %n connection(s) will ask for them.", "", askLater) : "");
            root.ticked = ({});
            root.tickedCount = 0;
            root.say(root.outcome);
        }
    }

    Loader {
        id: picker

        active: false
        source: "ImportFilePicker.qml"
        onLoaded: {
            item.accepted.connect(() => root.read(root.connections.toLocalPath(item.selectedFile)));
            item.open();
        }
    }

    contentItem: ColumnLayout {
        spacing: Theme.spacing * 2

        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.spacing * 2

            Text {
                Layout.fillWidth: true
                text: qsTr("File: %1").arg(root.path)
                font.pointSize: Theme.fontSize
                color: Theme.fgMuted
                wrapMode: Text.WrapAnywhere

                Accessible.role: Accessible.StaticText
                Accessible.name: text
            }

            QButton {
                id: chooseButton

                text: qsTr("Choose file…")
                enabled: !importer.busy
                onClicked: {
                    if (picker.item)
                        picker.item.open();
                    else
                        picker.active = true;
                }
            }
        }

        Text {
            Layout.fillWidth: true
            visible: text !== ""
            text: importer.busy ? qsTr("Working…") : importer.errorMessage !== "" ? importer.errorMessage : root.outcome !== "" ? root.outcome : importer.passwordsUnreadable ? qsTr("The saved passwords could not be read (DBeaver master password?). Quarry will ask for them when connecting.") : ""
            font.pointSize: Theme.fontSize
            color: Theme.fgDefault
            wrapMode: Text.WordWrap

            Accessible.role: Accessible.StaticText
            Accessible.name: text
        }

        ListView {
            id: list

            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: importer.rows
            boundsBehavior: Flickable.StopAtBounds

            Accessible.role: Accessible.List
            Accessible.name: qsTr("Connections found")

            T.ScrollBar.vertical: QScrollBar {}

            delegate: RowLayout {
                id: entry

                required property int index
                required property var modelData

                width: list.width
                spacing: Theme.spacing * 2

                QCheckBox {
                    Layout.fillWidth: true
                    text: [entry.modelData.name, entry.modelData.engine, entry.modelData.summary].filter(s => s !== "").join(" · ") + (entry.modelData.exists ? " — " + qsTr("already saved") : "") + (entry.modelData.supported ? "" : " — " + qsTr("not supported"))
                    enabled: entry.modelData.supported && !importer.busy
                    checked: root.ticked[entry.index] === true
                    Accessible.name: text + (entry.modelData.production ? ", " + qsTr("production") : "")
                    onToggled: root.tick(entry.index, checked)
                    // The list follows the keyboard.
                    onActiveFocusChanged: {
                        if (activeFocus)
                            list.positionViewAtIndex(entry.index, ListView.Contain);
                    }
                }

                ProductionBadge {
                    visible: entry.modelData.production
                }
            }
        }

        RowLayout {
            Layout.alignment: Qt.AlignRight
            spacing: Theme.spacing * 2

            QButton {
                text: qsTr("Close")
                onClicked: root.close()
            }

            QButton {
                id: importButton

                text: qsTr("Import")
                variant: "primary"
                enabled: root.tickedCount > 0 && !importer.busy
                Accessible.description: enabled ? "" : qsTr("Tick at least one connection")
                onClicked: importer.importRows(Object.keys(root.ticked).map(Number))
            }
        }
    }
}
