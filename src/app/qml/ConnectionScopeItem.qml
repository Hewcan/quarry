pragma ComponentBehavior: Bound
import QtQuick
import Quarry.Controls

// One option of the search menu of the connection list: a radio item (exactly one is checked).
// Split from ConnectionList.qml; `list` is the list it belongs to.
QMenuItem {
    // The ConnectionList this part belongs to.
    required property Item list

    required property int scope

    text: list.scopeLabel(scope)
    checkable: true
    autoExclusive: true
    checked: list.filterScope === scope
    onTriggered: list.filterScope = scope
}
