pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Quarry.Controls

// "New table…" and "Edit table…" (H31): the form, then the SQL it makes. The second page is the
// confirmation: it shows exactly the statements that run (one transaction), says which columns are
// lost with their data, and in production asks for the connection name.
QDialog {
    id: root

    required property var connections // ConnectionController

    readonly property alias editor: editor
    readonly property alias form: form
    readonly property alias list: statementList
    readonly property alias nameInput: productionName
    readonly property alias errorPanel: errorPanel
    readonly property alias droppedWarning: droppedLabel
    readonly property alias reviewButton: reviewBtn
    readonly property alias backButton: backBtn
    readonly property alias applyButton: applyBtn
    readonly property alias stopButton: stopBtn
    readonly property alias cancelButton: cancelBtn
    readonly property alias discardDialog: discardDialog
    readonly property bool applying: editor.state === "applying"
    readonly property bool reviewing: editor.statements.length > 0
    readonly property bool canApply: reviewing && !applying && (!editor.production || productionName.matches)
    // The last thing sent to the screen reader (tests read it).
    property string lastAnnouncement: ""

    // TableEditorController.applied(), once the dialog is closed.
    signal tableSaved(string connectionId, var parts, var before)

    function openFor(connectionId, scope, table) {
        if (!editor.openFor(connectionId, scope, table))
            return;
        productionName.clear();
        open();
    }

    function say(text, assertive) {
        lastAnnouncement = text;
        root.contentItem.Accessible.announce(text, assertive ? Accessible.Assertive : Accessible.Polite);
    }

    function review() {
        productionName.clear();
        if (editor.review()) {
            statementList.forceActiveFocus(Qt.TabFocusReason);
            say([qsTr("Review the SQL"), summary.text, droppedLabel.text].filter(t => t !== "").join(". "), false);
        } else {
            say(editor.errorMessage, true);
        }
    }

    function back() {
        editor.edit();
        reviewBtn.forceActiveFocus(Qt.TabFocusReason);
    }

    function apply() {
        if (!canApply)
            return;
        if (editor.apply(productionName.text)) {
            stopBtn.forceActiveFocus(Qt.TabFocusReason);
            say(qsTr("Applying the changes…"), false);
        } else {
            say(editor.errorMessage, true);
        }
    }

    function requestClose() {
        if (applying)
            editor.cancel();
        else if (editor.dirty)
            discardDialog.open();
        else
            close();
    }

    title: editor.creating ? qsTr("New table in %1").arg(editor.scopeText) : qsTr("Edit table %1").arg(editor.originalName)
    accessibleDescription: qsTr("Fill in the form, then review the SQL before it runs.")
    closePolicy: editor.dirty || applying ? T.Popup.NoAutoClose : T.Popup.CloseOnEscape
    width: Math.min(Theme.controlHeight * 32, parent.width - Theme.controlHeight)
    height: Math.min(Theme.controlHeight * 24, parent.height - Theme.controlHeight)

    onOpened: (form.visible ? form.nameField : cancelBtn).forceActiveFocus(Qt.TabFocusReason)
    onClosed: {
        if (discardDialog.visible) {
            discardDialog.opener = null;
            discardDialog.close();
        }
        editor.close();
    }

    TableEditorController {
        id: editor

        connections: root.connections

        onStateChanged: {
            if (state === "failed" && root.visible) {
                root.say(errorMessage, true);
            } else if (state === "ready" && root.opened && cancelBtn.activeFocus && !root.reviewing) {
                form.nameField.forceActiveFocus(Qt.TabFocusReason);
            }
        }
        onApplied: (connectionId, parts, before) => {
            root.close();
            root.tableSaved(connectionId, parts, before);
        }
        onApplyFailed: {
            backBtn.forceActiveFocus(Qt.TabFocusReason);
            root.say(errorMessage + " " + errorHint, true);
        }
    }

    ConfirmActionDialog {
        id: discardDialog

        title: qsTr("Discard unsaved changes?")
        message: qsTr("What you filled in for this table will be lost. The database has not been changed.")
        confirmText: qsTr("Discard")
        cancelText: qsTr("Keep editing")
        onConfirmed: {
            discardDialog.opener = null;
            root.close();
        }
    }

    contentItem: ColumnLayout {
        spacing: Theme.spacing * 2

        Keys.onEscapePressed: event => {
            event.accepted = root.applying || editor.dirty;
            if (event.accepted)
                root.requestClose();
        }

        Text {
            Layout.fillWidth: true
            visible: editor.state === "loading"
            text: qsTr("Reading the table…")
            font.pointSize: Theme.fontSize
            color: Theme.fgDefault

            Accessible.role: Accessible.StaticText
            Accessible.name: text
        }

        ErrorPanel {
            id: errorPanel

            Layout.fillWidth: true
            visible: editor.errorMessage !== ""
            title: root.reviewing ? qsTr("The changes were not applied") : editor.state === "failed" ? qsTr("The table cannot be edited") : qsTr("The form needs a change")
            message: editor.errorMessage
            hint: editor.errorHint
            detail: editor.errorDetail
        }

        TableEditorForm {
            id: form

            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: editor.state === "ready" && !root.reviewing
            editor: root.editor
            onSaid: text => root.say(text, false)
        }

        // ---- the review ----
        RowLayout {
            Layout.fillWidth: true
            visible: root.reviewing
            spacing: Theme.spacing * 2

            Text {
                id: summary

                Layout.fillWidth: true
                text: qsTr("%n statement(s) will run on “%1”, exactly as shown, in one transaction: all of them or none.", "", editor.statements.length).arg(editor.connectionName)
                font.pointSize: Theme.fontSize
                color: Theme.fgDefault
                wrapMode: Text.WordWrap

                Accessible.role: Accessible.StaticText
                Accessible.name: text
            }

            ProductionBadge {
                visible: editor.production
            }
        }

        RowLayout {
            Layout.fillWidth: true
            visible: root.reviewing && droppedLabel.text !== ""
            spacing: Theme.spacing

            Icon {
                Layout.alignment: Qt.AlignTop
                text: Icons.triangleAlert
                color: Theme.warning
            }

            Text {
                id: droppedLabel

                Layout.fillWidth: true
                text: editor.droppedColumns.length > 0 ? qsTr("These columns are deleted with all their data: %1").arg(editor.droppedColumns.join(", ")) : ""
                font.pointSize: Theme.fontSize
                font.bold: true
                color: Theme.fgDefault
                wrapMode: Text.WordWrap

                Accessible.role: Accessible.StaticText
                Accessible.name: text
            }
        }

        StatementList {
            id: statementList

            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: root.reviewing
            model: editor.statements.map((sql, i) => ({
                        "number": i + 1,
                        "row": "",
                        "sql": sql,
                        "parameters": []
                    }))
        }

        TypeToConfirm {
            id: productionName

            Layout.fillWidth: true
            visible: root.reviewing && editor.production
            enabled: !root.applying
            expected: editor.connectionName
            accessibleName: qsTr("Type the connection name “%1” to confirm").arg(editor.connectionName)
            pendingText: qsTr("This is a production database. Type the name of the connection, capitals included, to apply the changes.")
            onAccepted: root.apply()
        }

        // Keeps the buttons at the bottom while there is no page.
        Item {
            Layout.fillHeight: true
            visible: !form.visible && !root.reviewing
        }

        RowLayout {
            Layout.alignment: Qt.AlignRight
            spacing: Theme.spacing * 2

            QButton {
                id: cancelBtn

                text: editor.state === "failed" ? qsTr("Close") : qsTr("Cancel")
                visible: !root.applying
                onClicked: root.requestClose()
            }

            QButton {
                id: stopBtn

                text: qsTr("Stop")
                visible: root.applying
                Accessible.description: qsTr("Stops the change and undoes what it did")
                onClicked: editor.cancel()
            }

            QButton {
                id: backBtn

                text: qsTr("Back to the form")
                visible: root.reviewing
                enabled: !root.applying
                onClicked: root.back()
            }

            QButton {
                id: reviewBtn

                text: qsTr("Review SQL")
                variant: "primary"
                visible: !root.reviewing
                enabled: editor.state === "ready"
                onClicked: root.review()
            }

            QButton {
                id: applyBtn

                text: root.applying ? qsTr("Applying…") : editor.production ? qsTr("Apply to production") : editor.creating ? qsTr("Create table") : qsTr("Apply changes")
                variant: editor.production ? "danger" : "primary"
                visible: root.reviewing
                enabled: root.canApply
                Accessible.description: enabled || root.applying ? "" : qsTr("Type the connection name to enable it")
                onClicked: root.apply()
            }
        }
    }
}
