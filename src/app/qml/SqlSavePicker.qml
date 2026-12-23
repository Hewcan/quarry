import QtQuick
import QtQuick.Dialogs

// The platform file dialog for saving a query as a .sql file. Loaded on demand, like FilePicker.
FileDialog {
    // The tab being saved: it can stop being the current one while the dialog is open.
    property string tabId: ""

    title: qsTr("Save query")
    fileMode: FileDialog.SaveFile
    defaultSuffix: "sql"
    nameFilters: [qsTr("SQL files (*.sql)"), qsTr("All files (*)")]
}
