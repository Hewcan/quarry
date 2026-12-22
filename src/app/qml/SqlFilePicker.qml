import QtQuick
import QtQuick.Dialogs

// The platform file dialog for "Open SQL file". Loaded on demand, like FilePicker.
FileDialog {
    title: qsTr("Open SQL file")
    fileMode: FileDialog.OpenFiles
    nameFilters: [qsTr("SQL files (*.sql)"), qsTr("All files (*)")]
}
