pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Quarry.Controls

// The first step of a new connection: the cards of the database engines and their search box.
// Split from ConnectionDialog.qml; `dialog` is the dialog it belongs to.
ColumnLayout {
    id: picker

    // The ConnectionDialog this part belongs to.
    required property QDialog dialog

    readonly property alias cards: cards
    readonly property alias searchInput: searchInput

    Layout.fillWidth: true
    Layout.fillHeight: true
    visible: dialog.phase === 0
    spacing: Theme.spacing * 2

    Text {
        Layout.fillWidth: true
        text: qsTr("Choose the database engine you want to connect to.")
        font.pointSize: Theme.fontSize
        color: Theme.fgMuted
        wrapMode: Text.WordWrap
    }

    // Filters the cards below as you type.
    QTextField {
        id: searchInput

        Layout.fillWidth: true
        rightPadding: clearSearch.visible ? clearSearch.width + Theme.spacing * 2 : Theme.spacing * 2
        placeholderText: qsTr("Search databases…")
        accessibleName: qsTr("Search databases")
        text: dialog.engineFilter
        onTextEdited: dialog.engineFilter = text
        onAccepted: {
            if (dialog.shownCatalog.length === 1)
                dialog.pickEngine(dialog.shownCatalog[0]);
        }
        Keys.onDownPressed: cards.forceActiveFocus(Qt.TabFocusReason)

        IconButton {
            id: clearSearch

            anchors.right: parent.right
            anchors.rightMargin: Theme.spacing
            anchors.verticalCenter: parent.verticalCenter
            visible: dialog.engineFilter !== ""
            iconGlyph: Icons.x
            accessibleName: qsTr("Clear search")
            onClicked: {
                dialog.engineFilter = "";
                searchInput.forceActiveFocus(Qt.MouseFocusReason);
            }
        }
    }

    GridView {
        id: cards

        readonly property int columns: Math.max(1, Math.min(4, Math.floor(width / (Theme.controlHeight * 4))))

        Layout.fillWidth: true
        Layout.fillHeight: true
        // The least the dialog leaves to it before scrolling as a whole.
        Layout.preferredHeight: Theme.controlHeight * 3
        clip: true
        cellWidth: Math.floor(width / columns)
        cellHeight: Theme.controlHeight * 3
        model: dialog.shownCatalog
        currentIndex: 0
        keyNavigationEnabled: true
        activeFocusOnTab: true
        boundsBehavior: Flickable.StopAtBounds

        Accessible.role: Accessible.List
        Accessible.name: qsTr("Database engines")

        Keys.onReturnPressed: pickCurrent()
        Keys.onEnterPressed: pickCurrent()
        Keys.onSpacePressed: pickCurrent()

        function pickCurrent() {
            if (currentIndex >= 0 && currentIndex < count)
                dialog.pickEngine(dialog.shownCatalog[currentIndex]);
        }

        T.ScrollBar.vertical: QScrollBar {}

        delegate: Item {
            id: card

            required property var modelData
            required property int index
            readonly property bool current: GridView.isCurrentItem

            width: cards.cellWidth
            height: cards.cellHeight

            Accessible.role: Accessible.Button
            Accessible.name: card.modelData.name
            Accessible.focusable: true
            Accessible.onPressAction: dialog.pickEngine(card.modelData)

            Rectangle {
                anchors.fill: parent
                anchors.margins: Theme.spacing
                radius: Theme.radius
                color: hover.hovered ? Theme.bgHover : Theme.bgSurface
                border.width: card.modelData.key === dialog.engineCard ? Theme.focusRingWidth : Theme.borderWidth
                border.color: card.modelData.key === dialog.engineCard ? Theme.accent : Theme.borderDefault

                ColumnLayout {
                    anchors.centerIn: parent
                    spacing: Theme.spacing

                    // shortcut: a monogram stands in for the official logo until the logo
                    // files (and their trademark terms) are added to the app resources.
                    Rectangle {
                        Layout.alignment: Qt.AlignHCenter
                        Layout.preferredWidth: Theme.controlHeight
                        Layout.preferredHeight: Theme.controlHeight
                        radius: width / 2
                        color: Theme.accent

                        Text {
                            anchors.centerIn: parent
                            text: card.modelData.mark
                            font.pointSize: Theme.fontSize
                            font.bold: true
                            color: Theme.fgOnAccent
                        }
                    }

                    Text {
                        Layout.alignment: Qt.AlignHCenter
                        text: card.modelData.name
                        font.pointSize: Theme.fontSize
                        color: Theme.fgDefault
                        elide: Text.ElideRight
                        Layout.maximumWidth: card.width - Theme.spacing * 4
                    }
                }

                HoverHandler {
                    id: hover
                }

                TapHandler {
                    onTapped: {
                        cards.currentIndex = card.index;
                        dialog.pickEngine(card.modelData);
                    }
                }
            }

            FocusRing {
                shown: card.current && cards.activeFocus
            }
        }
    }

    Text {
        Layout.fillWidth: true
        visible: dialog.shownCatalog.length === 0
        text: qsTr("No database matches your search.")
        font.pointSize: Theme.fontSize
        color: Theme.fgMuted
        wrapMode: Text.WordWrap
    }
}
