import QtQuick
import Quarry.Controls

// Shift + wheel scrolls sideways: Qt only does that by itself on macOS. Declared inside the
// Flickable it moves, so it takes the wheel before the Flickable does.
WheelHandler {
    id: root

    required property Flickable flickable

    // Mice only by default, and Linux reports a touchpad as such.
    acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
    acceptedModifiers: Qt.ShiftModifier
    target: null
    onWheel: event => {
        // macOS already swaps the axes, so take whichever one moved.
        const notches = (event.angleDelta.x || event.angleDelta.y) / 120;
        const view = root.flickable;
        const min = view.originX - view.leftMargin;
        const max = Math.max(min, view.originX + view.contentWidth + view.rightMargin - view.width);
        view.contentX = Math.max(min, Math.min(max, view.contentX - notches * Theme.controlHeight * 3));
    }
}
