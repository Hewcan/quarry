pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Quarry.Controls

// The sessions of a server (H32): who is connected, what each one runs, for how long and who blocks
// it. Reading it changes nothing; "Terminate…" is the only action and it asks first. The focus
// starts on the list: Up and Down choose a session, its whole query is shown below.
QDialog {
    id: root

    // SessionsController
    required property var controller
    readonly property var rows: controller.sessions
    readonly property var current: rows[sessionList.currentIndex] ?? null
    readonly property bool canTerminate: current !== null && !current.own && !controller.busy
    readonly property alias list: sessionList
    readonly property alias queryField: queryText
    readonly property alias refreshButton: refreshBtn
    readonly property alias terminateButton: terminateBtn
    readonly property alias closeButton: closeBtn
    readonly property alias confirmDialog: confirm
    property string lastAnnouncement: ""
    // The session that stays current when the list is read again.
    property string currentId: ""

    function openFor(connectionId) {
        currentId = "";
        controller.open(connectionId);
        open();
    }

    function announce(text, assertive) {
        lastAnnouncement = text;
        sessionList.Accessible.announce(text, assertive ? Accessible.Assertive : Accessible.Polite);
    }

    // "app@shop, client 10.0.0.5, psql, active for 3 s"
    function headline(row) {
        const parts = [row.database !== "" ? row.user + "@" + row.database : row.user, row.client, row.application];
        parts.push(row.state !== "" && row.duration !== "" ? qsTr("%1 for %2").arg(row.state).arg(row.duration) : row.state + row.duration);
        return parts.filter(p => p !== "").join(", ");
    }

    function blockedText(row) {
        return row.blockedBy === "?" ? qsTr("Waiting for a lock") : qsTr("Blocked by session %1").arg(row.blockedBy);
    }

    function describe(row) {
        const parts = [qsTr("Session %1").arg(row.id)];
        if (row.own)
            parts.push(qsTr("this session"));
        if (row.blockedBy !== "")
            parts.push(blockedText(row));
        parts.push(headline(row));
        if (row.query !== "")
            parts.push(row.query);
        return parts.filter(p => p !== "").join(", ");
    }

    title: controller.connectionName !== "" ? qsTr("Sessions of %1").arg(controller.connectionName) : qsTr("Server sessions")
    width: Math.min(Theme.controlHeight * 28, parent ? parent.width - Theme.controlHeight : Theme.controlHeight * 28)
    height: Math.min(implicitHeight, parent ? parent.height - Theme.controlHeight : implicitHeight)

    onOpened: sessionList.forceActiveFocus(Qt.TabFocusReason)
    onClosed: controller.close()

    Connections {
        target: root.controller

        function onAnnouncement(text, assertive) {
            if (root.visible)
                root.announce(text, assertive);
        }
    }

    TerminateSessionDialog {
        id: confirm

        onTerminateConfirmed: (id, typedName) => root.controller.terminate(id, typedName)
        // Not the button that opened it: it is disabled while the session is being ended.
        onClosed: sessionList.forceActiveFocus(Qt.TabFocusReason)
    }

    contentItem: ColumnLayout {
        spacing: Theme.spacing * 2

        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.spacing * 2

            ProductionBadge {
                visible: root.controller.production
            }

            Text {
                Layout.fillWidth: true
                text: root.controller.busy ? qsTr("Working…") : qsTr("%n session(s)", "", root.rows.length)
                font.pointSize: Theme.fontSize
                color: Theme.fgMuted
                elide: Text.ElideRight

                Accessible.role: Accessible.StaticText
                Accessible.name: text
            }

            // Stays enabled while it reads (the controller ignores it), so it keeps the focus.
            QButton {
                id: refreshBtn

                text: qsTr("Refresh")
                iconGlyph: Icons.refreshCw
                onClicked: root.controller.refresh()
            }
        }

        ErrorPanel {
            Layout.fillWidth: true
            visible: root.controller.errorMessage !== ""
            title: root.controller.errorTitle
            message: root.controller.errorMessage
            detail: root.controller.errorDetail
        }

        Text {
            Layout.fillWidth: true
            visible: root.controller.limited
            text: qsTr("Some details are missing: this account cannot read all the activity of the server.")
            font.pointSize: Theme.fontSize
            color: Theme.fgMuted
            wrapMode: Text.WordWrap

            Accessible.role: Accessible.StaticText
            Accessible.name: text
        }

        Text {
            Layout.fillWidth: true
            visible: root.controller.truncated
            text: qsTr("Only the first %n session(s) are shown.", "", root.rows.length)
            font.pointSize: Theme.fontSize
            color: Theme.fgMuted
            wrapMode: Text.WordWrap

            Accessible.role: Accessible.StaticText
            Accessible.name: text
        }

        ListView {
            id: sessionList

            readonly property var rows: root.rows

            // The model is set here, not bound: the view moves its index when the model changes, and
            // the session that was current has to be found again after that.
            onRowsChanged: {
                const id = root.currentId;
                model = rows;
                currentIndex = rows.length === 0 ? -1 : Math.max(0, rows.findIndex(r => r.id === id));
                root.currentId = rows[currentIndex]?.id ?? "";
                if (currentIndex >= 0)
                    positionViewAtIndex(currentIndex, ListView.Contain);
            }

            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.preferredHeight: Theme.controlHeight * 10
            Layout.minimumHeight: Theme.controlHeight * 3
            clip: true
            activeFocusOnTab: true
            keyNavigationEnabled: true
            currentIndex: -1
            boundsBehavior: Flickable.StopAtBounds

            Accessible.role: Accessible.List
            Accessible.name: qsTr("Sessions")
            Accessible.description: qsTr("Up and Down choose a session. Delete terminates it, after a confirmation.")
            Accessible.focusable: true

            T.ScrollBar.vertical: QScrollBar {
                id: listBar
            }

            onCurrentIndexChanged: {
                if (root.rows[currentIndex])
                    root.currentId = root.rows[currentIndex].id;
            }

            Keys.onDeletePressed: {
                if (terminateBtn.enabled)
                    terminateBtn.clicked();
            }

            delegate: Rectangle {
                id: item

                required property var modelData
                required property int index

                width: Math.max(0, sessionList.width - listBar.width)
                height: lines.implicitHeight + Theme.spacing * 2
                color: ListView.isCurrentItem ? Theme.bgHover : "transparent"

                Accessible.role: Accessible.ListItem
                Accessible.name: root.describe(modelData)
                Accessible.selected: ListView.isCurrentItem

                FocusRing {
                    shown: sessionList.activeFocus && item.ListView.isCurrentItem
                    inset: true
                }

                ColumnLayout {
                    id: lines

                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.margins: Theme.spacing
                    spacing: 0

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: Theme.spacing * 2

                        Text {
                            text: item.modelData.own ? qsTr("%1 (this session)").arg(item.modelData.id) : item.modelData.id
                            font.pointSize: Theme.fontSize
                            font.bold: true
                            color: Theme.fgDefault
                            Accessible.ignored: true
                        }

                        Text {
                            Layout.fillWidth: true
                            text: root.headline(item.modelData)
                            textFormat: Text.PlainText
                            font.pointSize: Theme.fontSize
                            color: Theme.fgDefault
                            elide: Text.ElideRight
                            Accessible.ignored: true
                        }

                        Icon {
                            visible: item.modelData.blockedBy !== ""
                            text: Icons.lock
                            color: Theme.danger
                        }

                        Text {
                            visible: item.modelData.blockedBy !== ""
                            text: visible ? root.blockedText(item.modelData) : ""
                            font.pointSize: Theme.fontSize
                            color: Theme.danger
                            Accessible.ignored: true
                        }
                    }

                    Text {
                        Layout.fillWidth: true
                        visible: text !== ""
                        text: item.modelData.query.slice(0, 300).replace(/\s+/g, " ").trim()
                        textFormat: Text.PlainText
                        font.family: Theme.monoFontFamily
                        font.pointSize: Theme.fontSize
                        color: Theme.fgMuted
                        elide: Text.ElideRight
                        maximumLineCount: 1
                        Accessible.ignored: true
                    }
                }

                MouseArea {
                    anchors.fill: parent
                    onClicked: {
                        sessionList.currentIndex = item.index;
                        sessionList.forceActiveFocus(Qt.MouseFocusReason);
                    }
                }
            }
        }

        // The whole query of the current session: it can be read, selected and copied.
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: Theme.controlHeight * 4
            Layout.minimumHeight: Theme.controlHeight * 2
            color: Theme.bgSurface
            border.width: Theme.borderWidth
            border.color: Theme.borderDefault
            radius: Theme.radius
            clip: true

            Flickable {
                id: queryFlick

                anchors.fill: parent
                anchors.margins: Theme.spacing
                contentWidth: width
                contentHeight: queryText.contentHeight
                clip: true
                boundsBehavior: Flickable.StopAtBounds

                T.ScrollBar.vertical: QScrollBar {
                    id: queryBar
                }

                TextEdit {
                    id: queryText

                    width: queryFlick.width - queryBar.width
                    text: root.current !== null && root.current.query !== "" ? root.current.query : qsTr("The server gives no query for this session.")
                    readOnly: true
                    selectByMouse: true
                    selectByKeyboard: true
                    wrapMode: TextEdit.Wrap
                    textFormat: TextEdit.PlainText
                    font.family: Theme.monoFontFamily
                    font.pointSize: Theme.fontSize
                    color: Theme.fgDefault
                    selectedTextColor: Theme.selectionFg
                    selectionColor: Theme.selectionBg
                    activeFocusOnTab: true

                    // The keyboard scrolls it: the view follows the cursor.
                    onCursorRectangleChanged: {
                        if (cursorRectangle.y < queryFlick.contentY)
                            queryFlick.contentY = cursorRectangle.y;
                        else if (cursorRectangle.y + cursorRectangle.height > queryFlick.contentY + queryFlick.height)
                            queryFlick.contentY = cursorRectangle.y + cursorRectangle.height - queryFlick.height;
                    }

                    Accessible.role: Accessible.EditableText
                    Accessible.name: qsTr("Query of the session")
                    Accessible.readOnly: true
                    Accessible.focusable: true
                }
            }

            FocusRing {
                shown: queryText.activeFocus
                inset: true
            }
        }

        Text {
            Layout.fillWidth: true
            visible: root.current !== null && root.current.own
            text: qsTr("This is Quarry's own session: it cannot be terminated from here.")
            font.pointSize: Theme.fontSize
            color: Theme.fgMuted
            wrapMode: Text.WordWrap

            Accessible.role: Accessible.StaticText
            Accessible.name: text
        }

        RowLayout {
            Layout.alignment: Qt.AlignRight
            spacing: Theme.spacing * 2

            QButton {
                id: terminateBtn

                text: qsTr("Terminate…")
                variant: "danger"
                enabled: root.canTerminate
                Accessible.description: root.current === null ? qsTr("Choose a session first.") : root.current.own ? qsTr("This is Quarry's own session: it cannot be terminated from here.") : ""
                onClicked: confirm.openFor(root.current.id, root.headline(root.current) + (root.current.query !== "" ? "\n" + root.current.query.slice(0, 300) : ""), root.controller.connectionName, root.controller.production)
            }

            QButton {
                id: closeBtn

                text: qsTr("Close")
                onClicked: root.close()
            }
        }
    }
}
