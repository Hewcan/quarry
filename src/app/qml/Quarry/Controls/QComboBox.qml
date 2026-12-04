pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Templates as T

// Non-editable combo box. `accessibleName` is its label; the current value is read separately.
T.ComboBox {
    id: control

    property string accessibleName: ""
    // Why the combo is disabled. A disabled combo takes no focus, so the owner also shows the
    // reason as visible text next to it; this is the reinforcement for the reading cursor.
    property string disabledReason: ""
    readonly property alias tooltip: disabledTip
    // A colored combo (the connection chooser): the owner passes the fill and a color that reads
    // on it (>= 4.5:1). What is chosen is still said in text, never by the color alone.
    property color tintColor: Qt.alpha(Theme.bgSurface, 0)
    property color tintInk: Qt.alpha(Theme.bgSurface, 0)
    readonly property bool tinted: tintColor.a > 0

    implicitWidth: Math.max(implicitBackgroundWidth + leftInset + rightInset, implicitContentWidth + leftPadding + rightPadding)
    implicitHeight: Math.max(implicitBackgroundHeight + topInset + bottomInset, implicitContentHeight + topPadding + bottomPadding, Theme.controlHeight)
    verticalPadding: Theme.spacing
    leftPadding: Theme.spacing * 2
    rightPadding: Theme.spacing * 2 + (indicator ? indicator.width + spacing : 0)
    spacing: Theme.spacing
    font.pointSize: Theme.fontSize
    focusPolicy: Qt.StrongFocus
    hoverEnabled: true
    opacity: enabled ? 1 : Theme.disabledOpacity

    Accessible.role: Accessible.ComboBox
    Accessible.name: accessibleName !== "" ? accessibleName : displayText
    Accessible.description: !enabled && disabledReason !== "" ? (displayText !== "" ? disabledReason + ", " + displayText : disabledReason) : (accessibleName !== "" ? displayText : "")
    Accessible.focusable: true
    Accessible.expandable: true
    Accessible.expanded: popup.visible

    delegate: T.ItemDelegate {
        id: item

        required property var model
        required property int index

        width: ListView.view ? ListView.view.width : control.width
        implicitHeight: Math.max(Theme.controlHeight, implicitContentHeight + topPadding + bottomPadding)
        verticalPadding: Theme.spacing
        horizontalPadding: Theme.spacing * 2
        font.pointSize: Theme.fontSize
        text: model[control.textRole !== "" ? control.textRole : "modelData"]
        highlighted: control.highlightedIndex === index

        Accessible.role: Accessible.ListItem
        Accessible.name: text
        Accessible.selected: control.currentIndex === index

        contentItem: Text {
            text: item.text
            font: item.font
            color: Theme.fgDefault
            elide: Text.ElideRight
            verticalAlignment: Text.AlignVCenter
        }

        background: Rectangle {
            color: item.highlighted || item.hovered ? Theme.bgHover : Qt.alpha(Theme.bgRaised, 0)

            // The current value is marked with an accent bar, not only a fill.
            Rectangle {
                visible: control.currentIndex === item.index
                width: Theme.focusRingWidth
                height: parent.height
                color: Theme.accent
            }
        }
    }

    indicator: Icon {
        x: control.width - width - Theme.spacing * 2
        y: control.topPadding + (control.availableHeight - height) / 2
        text: Icons.chevronDown
        color: control.tinted ? control.tintInk : control.enabled ? Theme.fgDefault : Theme.fgDisabled
    }

    contentItem: Text {
        text: control.displayText
        font: control.font
        color: control.tinted ? control.tintInk : control.enabled ? Theme.fgDefault : Theme.fgDisabled
        elide: Text.ElideRight
        verticalAlignment: Text.AlignVCenter
    }

    background: Rectangle {
        implicitHeight: Theme.controlHeight
        radius: Theme.radius
        color: control.tinted ? control.tintColor : control.down ? Theme.bgPressed : control.hovered ? Theme.bgHover : Theme.bgRaised
        border.width: control.visualFocus || control.down || control.hovered ? Theme.focusRingWidth : Theme.borderWidth
        border.color: control.tinted ? control.tintInk : !control.enabled ? Theme.borderDefault : control.visualFocus ? Theme.focusRing : Theme.borderStrong

        // Hover on a colored combo: a veil of the readable color.
        Rectangle {
            anchors.fill: parent
            radius: parent.radius
            visible: control.tinted && (control.hovered || control.down)
            color: Qt.alpha(control.tintInk, 0.16)
        }
    }

    popup: T.Popup {
        y: control.height + Theme.popupGap
        width: control.width
        implicitHeight: Math.min(contentItem.implicitHeight + topPadding + bottomPadding, Theme.controlHeight * 10)
        padding: Theme.borderWidth

        contentItem: ListView {
            clip: true
            implicitHeight: contentHeight
            model: control.popup.visible ? control.delegateModel : null
            currentIndex: control.highlightedIndex

            // Do not repeat the combo's name here; the combo itself already carries it.
            Accessible.role: Accessible.List
        }

        background: Rectangle {
            radius: Theme.radius
            color: Theme.bgRaised
            border.width: Theme.borderWidth
            border.color: Theme.borderStrong
        }
    }

    QToolTip {
        id: disabledTip

        visible: !control.enabled && control.disabledReason !== "" && control.hovered
        delay: 500
        text: !control.enabled ? control.disabledReason : ""
    }

    FocusRing {
        shown: control.visualFocus
    }
}
