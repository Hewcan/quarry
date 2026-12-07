pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Quarry.Controls

// The progress of a dump or restore: the bar, the log and the result or the failure. Split from
// DumpDialog.qml; `dialog` is the dialog it belongs to.
ColumnLayout {
    id: progress

    // The DumpDialog this part belongs to.
    required property QDialog dialog

    readonly property alias bar: bar
    readonly property alias failure: failure
    readonly property alias logList: logList
    readonly property alias progressText: progressText

    Layout.fillWidth: true
    Layout.preferredWidth: Theme.controlHeight * 24
    visible: !dialog.formShown
    spacing: Theme.spacing * 2

    RowLayout {
        Layout.fillWidth: true
        spacing: Theme.spacing
        visible: dialog.stateName !== "failed"

        Icon {
            Layout.alignment: Qt.AlignTop
            text: dialog.stateName === "done" ? Icons.circleCheck : dialog.stateName === "cancelled" ? Icons.info : Icons.loaderCircle
            color: dialog.stateName === "done" ? Theme.success : Theme.fgMuted
        }

        // The name stays the same while the step changes, and the step is not an
        // announcement: a screen reader reads it when the user goes there.
        Text {
            id: progressText

            Layout.fillWidth: true
            text: dialog.stateName === "preparing" ? qsTr("Preparing…") : dialog.stateName === "done" ? dialog.controller.resultText : dialog.stateName === "cancelled" ? (dialog.isDump ? qsTr("Dump cancelled. No file was written.") : qsTr("Restore cancelled. The database was rolled back where the engine allows it.")) : dialog.controller.cancelling ? qsTr("Cancelling…") : dialog.controller.step !== "" ? dialog.controller.step : (dialog.isDump ? qsTr("Dumping…") : qsTr("Restoring…"))
            font.pointSize: Theme.fontSize
            font.bold: true
            color: Theme.fgDefault
            wrapMode: Text.WrapAnywhere

            Accessible.role: Accessible.StaticText
            Accessible.name: dialog.isDump ? qsTr("Dump progress") : qsTr("Restore progress")
            Accessible.description: text
        }
    }

    // A bar built from tokens: a determinate fill, or (total 0) a segment that moves.
    // The text above says the same in words.
    Rectangle {
        id: bar

        readonly property bool indeterminate: dialog.controller.progressTotal <= 0
        readonly property real fraction: indeterminate ? 0 : Math.min(1, dialog.controller.progressDone / dialog.controller.progressTotal)

        Layout.fillWidth: true
        Layout.preferredHeight: Theme.spacing * 2
        visible: dialog.busy
        radius: Theme.radius
        color: Theme.bgSurface
        border.width: Theme.borderWidth
        border.color: Theme.borderDefault
        clip: true

        Accessible.role: Accessible.ProgressBar
        Accessible.name: dialog.isDump ? qsTr("Dump progress") : qsTr("Restore progress")
        Accessible.description: indeterminate ? qsTr("In progress") : qsTr("%1 of %2").arg(dialog.controller.progressDone).arg(dialog.controller.progressTotal)

        Rectangle {
            id: fill

            height: parent.height
            radius: Theme.radius
            color: Theme.accent
            width: bar.indeterminate ? Math.round(parent.width / 4) : Math.round(parent.width * bar.fraction)

            SequentialAnimation on x {
                running: bar.indeterminate && bar.visible && Theme.animationDuration > 0
                loops: Animation.Infinite

                NumberAnimation {
                    from: 0
                    to: bar.width - fill.width
                    duration: Theme.animationDuration * 8
                }

                NumberAnimation {
                    from: bar.width - fill.width
                    to: 0
                    duration: Theme.animationDuration * 8
                }
            }
        }
    }

    Text {
        visible: dialog.busy && !bar.indeterminate
        text: qsTr("%1 of %2").arg(dialog.controller.progressDone).arg(dialog.controller.progressTotal)
        font.pointSize: Theme.fontSize
        color: Theme.fgMuted
    }

    ErrorPanel {
        id: failure

        Layout.fillWidth: true
        visible: dialog.stateName === "failed"
        title: dialog.isDump ? qsTr("The dump failed") : qsTr("The restore failed")
        message: dialog.controller.errorMessage
        hint: dialog.isDump ? qsTr("No file was written. An existing file with that name was left as it was.") : qsTr("The restore was rolled back where the engine allows it: check the log below.")
        detail: dialog.controller.errorDetail
    }

    Text {
        id: logLabel

        text: qsTr("Log")
        font.pointSize: Theme.fontSize
        font.bold: true
        color: Theme.fgDefault
    }

    // The tool's own output, newest line last; follows the end while it grows.
    ListView {
        id: logList

        Layout.fillWidth: true
        Layout.preferredHeight: Theme.controlHeight * 6
        clip: true
        model: dialog.controller.log
        activeFocusOnTab: true
        focusPolicy: Qt.StrongFocus
        keyNavigationEnabled: true
        boundsBehavior: Flickable.StopAtBounds
        T.ScrollBar.vertical: QScrollBar {
            id: logBar
        }
        onCountChanged: {
            if (atYEnd || count <= 1)
                Qt.callLater(() => logList.positionViewAtEnd());
        }

        Accessible.role: Accessible.List
        Accessible.name: logLabel.text
        Accessible.focusable: true

        delegate: Text {
            required property string modelData

            width: Math.max(0, logList.width - logBar.width)
            text: modelData
            font.family: Theme.monoFontFamily
            font.pointSize: Theme.fontSize
            color: Theme.fgDefault
            wrapMode: Text.WrapAnywhere

            Accessible.role: Accessible.ListItem
            Accessible.name: text
        }

        Rectangle {
            anchors.fill: parent
            z: -1
            color: Theme.bgSurface
            border.width: Theme.borderWidth
            border.color: Theme.borderDefault
            radius: Theme.radius
        }

        FocusRing {
            shown: logList.activeFocus
            inset: true
        }
    }
}
