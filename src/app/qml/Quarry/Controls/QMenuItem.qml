pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T

T.MenuItem {
    id: control

    // Already formatted shortcut text shown at the right edge, e.g. "Ctrl+T".
    property string shortcutText: ""
    // Optional Lucide glyph shown before the label.
    property string iconGlyph: ""
    // Why the item is unavailable. Shown under the title while the item is disabled (a disabled
    // item takes no focus, so a description alone would never be reached) and read with it.
    property string disabledReason: ""
    // What the menu needs to size itself to its content: the natural width of the title and of what
    // sits after it (shortcut, submenu arrow), whether or not the item is on screen.
    readonly property real titleWidth: titleLabel.implicitWidth + (iconGlyph !== "" ? glyphIcon.implicitWidth + Theme.spacing : 0)
    readonly property real accessoryWidth: (shortcutText !== "" ? shortcutLabel.implicitWidth : 0) + (subMenu ? control.arrow.width + (shortcutText !== "" ? spacing : 0) : 0)

    implicitWidth: Math.max(implicitBackgroundWidth + leftInset + rightInset, implicitContentWidth + leftPadding + rightPadding)
    implicitHeight: Math.max(implicitBackgroundHeight + topInset + bottomInset, implicitContentHeight + topPadding + bottomPadding, Theme.controlHeight)
    verticalPadding: Theme.spacing
    horizontalPadding: Theme.spacing * 2
    spacing: Theme.spacing * 4 // the fixed gap between the title and its shortcut
    font.pointSize: Theme.fontSize
    focusPolicy: Qt.StrongFocus
    hoverEnabled: true
    opacity: enabled ? 1 : Theme.disabledOpacity

    Accessible.role: Accessible.MenuItem
    Accessible.name: text
    Accessible.description: !enabled && disabledReason !== "" ? disabledReason : shortcutText
    Accessible.focusable: true
    Accessible.checkable: checkable
    Accessible.checked: checked
    Accessible.onPressAction: control.triggered()

    indicator: Icon {
        x: control.mirrored ? control.width - width - control.rightPadding : control.leftPadding
        y: control.topPadding + (control.availableHeight - height) / 2
        visible: control.checked
        text: Icons.check
        color: control.enabled ? Theme.fgDefault : Theme.fgDisabled
    }

    arrow: Icon {
        x: control.mirrored ? control.leftPadding : control.width - width - control.rightPadding
        y: control.topPadding + (control.availableHeight - height) / 2
        visible: control.subMenu
        text: Icons.chevronRight
        color: control.enabled ? Theme.fgDefault : Theme.fgDisabled
    }

    // The title gives way first (elides); the shortcut and the arrow never do.
    contentItem: RowLayout {
        spacing: control.spacing

        ColumnLayout {
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            spacing: 0

            RowLayout {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                spacing: Theme.spacing

                Icon {
                    id: glyphIcon

                    visible: control.iconGlyph !== ""
                    text: control.iconGlyph
                    color: control.enabled ? Theme.fgDefault : Theme.fgDisabled
                }

                Text {
                    id: titleLabel

                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    leftPadding: control.checkable && control.iconGlyph === "" ? control.indicator.width + Theme.spacing : 0
                    text: control.text
                    font: control.font
                    color: control.enabled ? Theme.fgDefault : Theme.fgDisabled
                    elide: Text.ElideRight
                    verticalAlignment: Text.AlignVCenter
                }
            }

            // Preferred width 0: the reason wraps to the menu's width, it never widens the menu.
            Text {
                Layout.fillWidth: true
                Layout.preferredWidth: 0
                Layout.minimumWidth: 0
                visible: !control.enabled && control.disabledReason !== ""
                text: control.disabledReason
                font.pointSize: Theme.fontSize
                color: Theme.fgMuted
                wrapMode: Text.WordWrap
            }
        }

        Text {
            id: shortcutLabel

            Layout.minimumWidth: implicitWidth
            visible: control.shortcutText !== ""
            text: control.shortcutText
            font: control.font
            color: control.enabled ? Theme.fgMuted : Theme.fgDisabled
            verticalAlignment: Text.AlignVCenter
        }

        Item {
            // Room for the arrow, which is drawn by the item itself.
            visible: control.subMenu
            implicitWidth: control.arrow.width
        }
    }

    background: Rectangle {
        implicitHeight: Theme.controlHeight
        radius: Theme.radius
        color: control.enabled && (control.highlighted || control.hovered) ? Theme.bgHover : Qt.alpha(Theme.bgRaised, 0)
        border.width: control.highlighted && control.enabled ? Theme.borderWidth : 0
        border.color: Theme.focusRing
    }
}
