pragma ComponentBehavior: Bound
import QtQuick
import Quarry.Controls

// The background of a header: the color of the tab's connection (UX.md). What goes on it uses
// `ink`, `mutedInk` and `controlInk`, which read on that color; without a color they are the
// usual ones.
Rectangle {
    id: root

    property int colorIndex: -1
    property color plainColor: Theme.bgSurface
    readonly property alias tinted: tint.active
    readonly property color ink: tint.ink
    readonly property color mutedInk: tint.active ? tint.ink : Theme.fgMuted
    // For the tintInk of a button: transparent leaves its own colors.
    readonly property color controlInk: tint.active ? tint.ink : Qt.alpha(Theme.bgSurface, 0)

    color: tint.active ? tint.fill : plainColor

    ConnectionTint {
        id: tint

        colorIndex: root.colorIndex
    }
}
