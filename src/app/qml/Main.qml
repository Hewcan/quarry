pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import Quarry.Controls

ApplicationWindow {
    id: root

    readonly property alias shell: shell

    width: 1100
    height: 720
    minimumWidth: 640
    minimumHeight: 400
    visible: true
    title: "Quarry " + Qt.application.version + (shell.activeTabTitle !== "" ? " - " + shell.activeTabTitle : "")
    color: Theme.bgCanvas
    font.pointSize: Theme.fontSize

    // Unsaved changes of a data tab are asked about first.
    onClosing: close => {
        close.accepted = root.shell.canQuit();
    }

    // Files from the command line or from a second launch (main.cpp).
    function openSqlFiles(urls) {
        if (root.visibility === Window.Minimized)
            root.showNormal();
        root.raise();
        root.requestActivate();
        root.shell.openSqlFiles(urls);
    }

    MainWindow {
        id: shell

        anchors.fill: parent
    }
}
