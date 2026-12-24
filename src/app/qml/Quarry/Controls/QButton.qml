pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Templates as T

// variant: "default" | "primary" | "danger" | "flat". Danger always shows its text and a warning
// icon, so it never relies on red alone. Hover/press also thicken the border (visible in
// high contrast, where fills may be identical).
T.Button {
    id: control

    property string variant: "default"
    property string iconGlyph: ""
    property string badgeGlyph: ""
    // Set (not transparent) when the button sits on a colored surface: the text, the icon and the
    // hover/press feedback then use this color, which the owner has made readable on it.
    property color tintInk: Qt.alpha(Theme.bgSurface, 0)
    readonly property bool tinted: tintInk.a > 0
    readonly property string effectiveGlyph: iconGlyph !== "" ? iconGlyph : (variant === "danger" ? Icons.triangleAlert : "")
    // A disabled button on a colored surface keeps the readable color (its opacity says it).
    readonly property color foreground: tinted ? tintInk
        : !enabled ? Theme.fgDisabled
        : variant === "primary" ? Theme.fgOnAccent
        : variant === "danger" ? Theme.danger
        : Theme.fgDefault

    implicitWidth: Math.max(implicitBackgroundWidth + leftInset + rightInset, implicitContentWidth + leftPadding + rightPadding, Theme.controlHeight)
    implicitHeight: Math.max(implicitBackgroundHeight + topInset + bottomInset, implicitContentHeight + topPadding + bottomPadding, Theme.controlHeight)
    verticalPadding: Theme.spacing
    horizontalPadding: Theme.spacing * 2
    spacing: Theme.spacing
    font.pointSize: Theme.fontSize
    focusPolicy: Qt.StrongFocus
    hoverEnabled: true
    opacity: enabled ? 1 : Theme.disabledOpacity

    Accessible.role: Accessible.Button
    Accessible.name: text
    Accessible.focusable: true
    Accessible.checkable: checkable
    Accessible.checked: checked
    Accessible.pressed: down
    Accessible.onPressAction: control.click()

    Keys.onReturnPressed: control.click()
    Keys.onEnterPressed: control.click()

    contentItem: Item {
        implicitWidth: row.implicitWidth
        implicitHeight: row.implicitHeight

        Row {
            id: row

            anchors.centerIn: parent
            spacing: control.spacing

            Icon {
                visible: control.effectiveGlyph !== ""
                text: control.effectiveGlyph
                color: control.foreground
                anchors.verticalCenter: parent.verticalCenter

                // Small mark over the corner, for a variant of the same action (play + "new").
                Icon {
                    visible: control.badgeGlyph !== ""
                    text: control.badgeGlyph
                    color: control.foreground
                    font.pointSize: Theme.fontSize * 0.8
                    anchors.horizontalCenter: parent.right
                    anchors.verticalCenter: parent.top
                    anchors.verticalCenterOffset: parent.height / 4
                }
            }

            Text {
                visible: text !== ""
                text: control.text
                font: control.font
                color: control.foreground
                anchors.verticalCenter: parent.verticalCenter
            }
        }
    }

    background: Rectangle {
        readonly property bool active: control.enabled && (control.down || control.hovered)

        implicitWidth: Theme.controlHeight
        implicitHeight: Theme.controlHeight
        radius: Theme.radius
        color: control.tinted ? (control.down ? Qt.alpha(control.tintInk, 0.3) : control.hovered ? Qt.alpha(control.tintInk, 0.18) : Qt.alpha(control.tintInk, 0))
            : !control.enabled ? (control.variant === "flat" ? Qt.alpha(Theme.bgSurface, 0) : Theme.bgCanvas)
            : control.variant === "primary" ? (active ? Theme.accentHover : Theme.accent)
            : control.down ? Theme.bgPressed
            : control.hovered ? Theme.bgHover
            : control.variant === "flat" ? Qt.alpha(Theme.bgSurface, 0)
            : Theme.bgRaised
        border.width: !control.enabled ? Theme.borderWidth : active ? Theme.focusRingWidth : (control.variant === "flat" ? 0 : Theme.borderWidth)
        border.color: control.tinted ? control.tintInk
            : !control.enabled ? Theme.borderDefault
            : control.variant === "danger" ? Theme.danger
            : control.variant === "primary" ? Theme.accentHover
            : Theme.borderStrong

        Behavior on color {
            ColorAnimation {
                duration: Theme.animationDuration
            }
        }
    }

    FocusRing {
        shown: control.visualFocus
        ringColor: control.tinted ? control.tintInk : Theme.focusRing
    }
}
