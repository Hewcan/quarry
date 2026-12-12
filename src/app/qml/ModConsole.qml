pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Quarry.Controls

// The mods console: the mods Quarry found, with their state and the button to activate or
// deactivate each, and below them the log of all of them (what they write, and why one stopped).
// Activating asks for the mod's permissions first (ModController.permissionRequested).
QDialog {
    id: root

    required property var mods // ModController
    readonly property alias closeButton: closeBtn
    readonly property alias modList: list
    readonly property alias logView: logView
    readonly property alias clearButton: clearBtn
    readonly property alias copyButton: copyBtn
    readonly property alias modFilterBox: modBox
    readonly property alias levelFilterBox: levelBox

    function announce(text, assertive) {
        root.Accessible.announce(text, assertive ? Accessible.Assertive : Accessible.Polite);
    }

    title: qsTr("Mods")
    accessibleDescription: qsTr("The mods Quarry found and what they log.")
    width: Math.min(implicitWidth, parent.width - Theme.controlHeight)
    height: Math.min(implicitHeight, parent.height - Theme.controlHeight)

    onOpened: {
        root.mods.log.modFilter = "";
        root.mods.log.minLevel = 0;
        modBox.currentIndex = 0;
        levelBox.currentIndex = 0;
        // The first mod's button, so the keyboard starts where the action is.
        const first = list.count > 0 ? list.itemAtIndex(0) : null;
        (first ? first.actionButton : closeBtn).forceActiveFocus(Qt.TabFocusReason);
    }

    contentItem: ColumnLayout {
        spacing: Theme.spacing * 2

        Heading {
            level: 3
            text: qsTr("Installed mods")
        }

        Item {
            Layout.fillWidth: true
            Layout.preferredWidth: Theme.controlHeight * 32
            Layout.preferredHeight: Math.min(Math.max(list.contentHeight, Theme.controlHeight * 3), Theme.controlHeight * 9)
            Layout.minimumHeight: Theme.controlHeight * 3

            ListView {
                id: list

                anchors.fill: parent
                visible: count > 0
                clip: true
                model: root.mods.mods
                spacing: Theme.spacing
                boundsBehavior: Flickable.StopAtBounds
                keyNavigationEnabled: false

                Accessible.role: Accessible.List
                Accessible.name: qsTr("Installed mods")
                Accessible.description: qsTr("%1 mods").arg(count)

                T.ScrollBar.vertical: QScrollBar {}

                delegate: Item {
                    id: row

                    required property int index
                    required property string modId
                    required property string name
                    required property string version
                    required property string description
                    required property string state
                    required property string stateText
                    required property string reason
                    required property bool active

                    readonly property alias actionButton: actionBtn

                    width: ListView.view.width
                    implicitHeight: Math.max(Theme.controlHeight, content.implicitHeight + Theme.spacing * 2)

                    Accessible.role: Accessible.ListItem
                    Accessible.name: qsTr("%1, version %2, %3").arg(row.name).arg(row.version).arg(row.stateText)
                    Accessible.description: [row.modId, row.reason, row.description].filter(s => s !== "").join(". ")

                    Rectangle {
                        anchors.fill: parent
                        radius: Theme.radius
                        color: Theme.bgSurface
                        border.width: Theme.borderWidth
                        border.color: Theme.borderDefault
                    }

                    RowLayout {
                        id: content

                        anchors.fill: parent
                        anchors.margins: Theme.spacing * 2
                        spacing: Theme.spacing * 2

                        // The state is a word beside the icon: color is only a reinforcement.
                        Icon {
                            Layout.alignment: Qt.AlignTop
                            text: row.state === "active" ? Icons.circleCheck : row.state === "disabled" ? Icons.circleAlert : Icons.minus
                            color: row.state === "active" ? Theme.success : row.state === "disabled" ? Theme.danger : Theme.fgMuted
                        }

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 0

                            Text {
                                Layout.fillWidth: true
                                text: qsTr("%1  ·  version %2  ·  %3").arg(row.name).arg(row.version).arg(row.stateText)
                                font.pointSize: Theme.fontSize
                                font.bold: true
                                color: Theme.fgDefault
                                wrapMode: Text.WordWrap
                                Accessible.ignored: true
                            }

                            Text {
                                Layout.fillWidth: true
                                text: row.modId
                                font.family: Theme.monoFontFamily
                                font.pointSize: Theme.fontSize
                                color: Theme.fgMuted
                                wrapMode: Text.WrapAnywhere
                                Accessible.ignored: true
                            }

                            Text {
                                Layout.fillWidth: true
                                visible: row.description !== ""
                                text: row.description
                                font.pointSize: Theme.fontSize
                                color: Theme.fgDefault
                                wrapMode: Text.WordWrap
                                Accessible.ignored: true
                            }

                            Text {
                                Layout.fillWidth: true
                                visible: row.state === "disabled"
                                text: qsTr("Turned off: %1").arg(row.reason)
                                font.pointSize: Theme.fontSize
                                color: Theme.fgDefault
                                wrapMode: Text.WordWrap
                                Accessible.ignored: true
                            }
                        }

                        QButton {
                            id: actionBtn

                            Layout.alignment: Qt.AlignTop
                            text: row.active ? qsTr("Deactivate") : qsTr("Activate")
                            Accessible.name: row.active ? qsTr("Deactivate %1").arg(row.name) : qsTr("Activate %1").arg(row.name)
                            onClicked: {
                                if (row.active)
                                    root.mods.deactivate(row.modId);
                                else
                                    root.mods.activate(row.modId);
                            }
                            // A list does not follow the focus by itself.
                            onActiveFocusChanged: {
                                if (activeFocus)
                                    list.positionViewAtIndex(row.index, ListView.Contain);
                            }
                        }
                    }
                }
            }

            Text {
                anchors.fill: parent
                anchors.margins: Theme.spacing * 2
                visible: list.count === 0
                text: qsTr("No mods found. Put each mod in its own folder inside %1, or create one with “quarry mod new <id>”.").arg(root.mods.modsDirectory)
                font.pointSize: Theme.fontSize
                color: Theme.fgMuted
                wrapMode: Text.WordWrap
                verticalAlignment: Text.AlignVCenter
                Accessible.role: Accessible.StaticText
                Accessible.name: text
            }
        }

        // Folders of the mods directory that are not valid mods: "<folder>: <reason>".
        ColumnLayout {
            Layout.fillWidth: true
            visible: root.mods.problems.length > 0
            spacing: Theme.spacing

            RowLayout {
                spacing: Theme.spacing

                Icon {
                    text: Icons.triangleAlert
                    color: Theme.warning
                }

                Text {
                    text: qsTr("Some folders are not valid mods:")
                    font.pointSize: Theme.fontSize
                    font.bold: true
                    color: Theme.fgDefault
                }
            }

            ListView {
                id: problems

                Layout.fillWidth: true
                Layout.preferredHeight: Math.min(contentHeight, Theme.controlHeight * 4)
                clip: true
                model: root.mods.problems
                activeFocusOnTab: true
                keyNavigationEnabled: true
                boundsBehavior: Flickable.StopAtBounds
                onCurrentIndexChanged: positionViewAtIndex(currentIndex, ListView.Contain)

                Accessible.role: Accessible.List
                Accessible.name: qsTr("Folders that are not valid mods")
                Accessible.focusable: true

                T.ScrollBar.vertical: QScrollBar {}

                delegate: Text {
                    required property string modelData
                    required property int index

                    width: ListView.view.width
                    text: modelData
                    font.pointSize: Theme.fontSize
                    color: Theme.fgDefault
                    wrapMode: Text.WordWrap
                    Accessible.role: Accessible.ListItem
                    Accessible.name: modelData
                    Accessible.selected: ListView.isCurrentItem
                }

                FocusRing {
                    shown: problems.activeFocus
                    inset: true
                }
            }
        }

        Heading {
            level: 3
            text: qsTr("Log")
        }

        Flow {
            Layout.fillWidth: true
            spacing: Theme.spacing * 2

            QComboBox {
                id: modBox

                // "All mods", then one entry per mod.
                readonly property var choices: {
                    const list = [{
                            "id": "",
                            "label": qsTr("All mods")
                        }];
                    for (let i = 0; i < root.mods.mods.count; ++i)
                        list.push({
                            "id": root.mods.mods.idAt(i),
                            "label": root.mods.mods.nameOf(root.mods.mods.idAt(i))
                        });
                    return list;
                }

                accessibleName: qsTr("Show the log of")
                model: choices
                textRole: "label"
                onActivated: root.mods.log.modFilter = choices[currentIndex].id
                // The list of mods changed: keep the choice, or go back to all of them.
                onChoicesChanged: {
                    const i = choices.findIndex(c => c.id === root.mods.log.modFilter);
                    currentIndex = Math.max(0, i);
                    if (i < 0)
                        root.mods.log.modFilter = "";
                }
            }

            QComboBox {
                id: levelBox

                accessibleName: qsTr("Show lines of level")
                model: [qsTr("All levels"), qsTr("Warnings and errors"), qsTr("Errors only")]
                onActivated: root.mods.log.minLevel = currentIndex
            }

            QButton {
                id: clearBtn

                text: qsTr("Clear")
                iconGlyph: Icons.trash2
                enabled: root.mods.log.count > 0
                Accessible.description: root.mods.log.modFilter !== "" ? qsTr("Clears the log of %1").arg(root.mods.mods.nameOf(root.mods.log.modFilter)) : qsTr("Clears the log of every mod")
                onClicked: {
                    root.mods.clearLog(root.mods.log.modFilter);
                    modBox.forceActiveFocus(Qt.TabFocusReason);
                }
            }

            QButton {
                id: copyBtn

                text: qsTr("Copy")
                iconGlyph: Icons.copy
                enabled: root.mods.log.count > 0
                Accessible.description: qsTr("Copies the lines shown to the clipboard")
                onClicked: root.mods.copyLog()
            }
        }

        ModLogView {
            id: logView

            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: Theme.controlHeight * 4
            log: root.mods.log
        }

        QButton {
            id: closeBtn

            Layout.alignment: Qt.AlignRight
            text: qsTr("Close")
            onClicked: root.close()
        }
    }
}
