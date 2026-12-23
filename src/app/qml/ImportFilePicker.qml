import QtQuick
import QtQuick.Dialogs

// The platform file dialog for "Import connections". Loaded on demand, like FilePicker.
FileDialog {
    title: qsTr("Choose the connections file")
    nameFilters: [qsTr("Connection files (data-sources*.json)"), qsTr("All files (*)")]
}
