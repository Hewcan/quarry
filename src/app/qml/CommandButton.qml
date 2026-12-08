import QtQuick
import Quarry.Controls

// A toolbar button for a Command: name, tooltip shortcut, enabled and toggle state follow it.
IconButton {
    required property Command command

    accessibleName: command.title
    shortcutText: command.shortcutText
    enabled: command.enabled
    Accessible.checkable: command.checkable
    Accessible.checked: command.checked
    onClicked: CommandRegistry.trigger(command.commandId)
}
