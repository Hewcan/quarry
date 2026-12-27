import QtQuick
import QtQuick.Dialogs

// The platform file dialog for "Open data file…". Loaded on demand, like FilePicker.
FileDialog {
    title: qsTr("Open data file")
    fileMode: FileDialog.OpenFiles
    nameFilters: [qsTr("Data files (*.csv *.tsv *.xlsx)"), qsTr("All files (*)")]
}
