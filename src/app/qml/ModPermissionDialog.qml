pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Quarry.Controls

// What a mod will be allowed to do, asked before it runs. Permissions that expose data or run code
// with Quarry's own access are marked with an icon and with words. The focus starts on Cancel.
QDialog {
    id: root

    property string modId: ""
    property string modName: ""
    property string modVersion: ""
    property string modDescription: ""
    property var permissions: [] // [{id, description, exposesData, warning}]
    readonly property alias cancelButton: cancelBtn
    readonly property alias allowButton: allowBtn
    readonly property alias permissionList: list

    signal activationConfirmed(string modId)

    function openFor(request) {
        modId = request.modId;
        modName = request.name;
        modVersion = request.version;
        modDescription = request.description;
        permissions = request.permissions;
        open();
    }

    title: qsTr("Activate “%1”?").arg(modName)
    accessibleDescription: permissions.length > 0 ? qsTr("Permissions requested: %1").arg(permissions.length) : qsTr("The mod asks for no permissions.")
    width: Math.min(implicitWidth, parent.width - Theme.controlHeight)

    onOpened: cancelBtn.forceActiveFocus(Qt.TabFocusReason)

    contentItem: ColumnLayout {
        spacing: Theme.spacing * 3

        Text {
            Layout.fillWidth: true
            Layout.preferredWidth: Theme.controlHeight * 22
            text: root.modVersion !== "" ? qsTr("%1 (version %2)").arg(root.modName).arg(root.modVersion) : root.modName
            font.pointSize: Theme.fontSize
            font.bold: true
            color: Theme.fgDefault
            wrapMode: Text.WordWrap
        }

        Text {
            Layout.fillWidth: true
            visible: root.modDescription !== ""
            text: root.modDescription
            font.pointSize: Theme.fontSize
            color: Theme.fgDefault
            wrapMode: Text.WordWrap
        }

        Text {
            Layout.fillWidth: true
            text: root.permissions.length > 0 ? qsTr("If you allow it, this mod will be able to:") : qsTr("This mod asks for no permissions. Its code runs when you activate it.")
            font.pointSize: Theme.fontSize
            color: Theme.fgDefault
            wrapMode: Text.WordWrap
        }

        ListView {
            id: list

            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(contentHeight, Theme.controlHeight * 10)
            visible: root.permissions.length > 0
            clip: true
            model: root.permissions
            activeFocusOnTab: true
            keyNavigationEnabled: true
            boundsBehavior: Flickable.StopAtBounds
            spacing: Theme.spacing
            onCurrentIndexChanged: positionViewAtIndex(currentIndex, ListView.Contain)

            Accessible.role: Accessible.List
            Accessible.name: qsTr("Permissions")
            Accessible.focusable: true

            T.ScrollBar.vertical: QScrollBar {}

            delegate: Item {
                id: row

                required property int index
                required property var modelData
                readonly property bool exposes: modelData.exposesData === true

                width: ListView.view.width
                implicitHeight: Math.max(Theme.controlHeight, content.implicitHeight + Theme.spacing * 2)

                Accessible.role: Accessible.ListItem
                Accessible.name: row.exposes ? modelData.description + ". " + modelData.warning : modelData.description
                Accessible.selected: ListView.isCurrentItem
                Accessible.focusable: true

                Rectangle {
                    anchors.fill: parent
                    radius: Theme.radius
                    color: row.ListView.isCurrentItem ? Theme.bgHover : Qt.alpha(Theme.bgRaised, 0)
                    border.width: row.exposes ? Theme.borderWidth : 0
                    border.color: Theme.warning
                }

                RowLayout {
                    id: content

                    anchors.fill: parent
                    anchors.margins: Theme.spacing
                    spacing: Theme.spacing * 2

                    Icon {
                        Layout.alignment: Qt.AlignTop
                        text: row.exposes ? Icons.shieldAlert : Icons.check
                        color: row.exposes ? Theme.warning : Theme.fgMuted
                    }

                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 0

                        Text {
                            Layout.fillWidth: true
                            text: row.modelData.description
                            font.pointSize: Theme.fontSize
                            color: Theme.fgDefault
                            wrapMode: Text.WordWrap
                            Accessible.ignored: true
                        }

                        // The warning is words, so it does not depend on the icon or its color.
                        Text {
                            Layout.fillWidth: true
                            visible: row.exposes
                            text: row.modelData.warning
                            font.pointSize: Theme.fontSize
                            font.bold: true
                            color: Theme.fgDefault
                            wrapMode: Text.WordWrap
                            Accessible.ignored: true
                        }
                    }
                }
            }

            FocusRing {
                shown: list.activeFocus
                inset: true
            }
        }

        RowLayout {
            Layout.alignment: Qt.AlignRight
            spacing: Theme.spacing * 2

            QButton {
                id: cancelBtn

                text: qsTr("Cancel")
                onClicked: root.close()
            }

            QButton {
                id: allowBtn

                text: qsTr("Allow and activate")
                variant: "primary"
                onClicked: {
                    root.activationConfirmed(root.modId);
                    root.close();
                }
            }
        }
    }
}
