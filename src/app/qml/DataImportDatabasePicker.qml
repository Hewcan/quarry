import QtQuick
import QtQuick.Dialogs

// The platform file dialog for the new database of a data file import. Loaded on demand, like
// FilePicker. An existing file is never overwritten, so it does not ask about that.
FileDialog {
    title: qsTr("Save the new database")
    fileMode: FileDialog.SaveFile
    options: FileDialog.DontConfirmOverwrite
    defaultSuffix: "db"
    nameFilters: [qsTr("SQLite databases (*.db *.sqlite *.sqlite3 *.db3)"), qsTr("All files (*)")]
}
