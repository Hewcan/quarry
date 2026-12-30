pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Quarry.Controls

// The ER diagram tab (H29): the tables of a schema and the foreign keys between them, read-only. It
// reads through ErDiagramController (Session::describe on the tree's metadata session, asynchronous):
// while it reads it says so, when it fails it says why and offers "Try again".
//
// Two views of the same data. The canvas (left) is for the eyes: boxes and lines, pan by dragging,
// zoom with the buttons, Ctrl+wheel or + / - / 0 when it has the focus. The list (right) is the
// equivalent for the keyboard and the screen reader, which a canvas is not: every table with its
// columns summary and every relation as a sentence. Choosing a table in the list marks it in the
// canvas and brings it into view. Export writes SVG (text) or PNG (an image of the canvas).
FocusScope {
    id: root

    required property var tabs // EditorTabsModel
    required property int row
    // ErDiagramController
    required property var diagrams
    property string tabId: ""
    property string tabTitle: ""
    property string connectionId: ""
    property string connectionName: ""
    property bool production: false
    property int colorIndex: -1

    readonly property bool isEditor: false
    readonly property bool isStructure: false
    readonly property bool isDiagram: true
    // ErDiagramController.infoOf()
    property var info: ({
            "state": "idle",
            "message": "",
            "detail": "",
            "tables": [],
            "relations": [],
            "edges": []
        })
    // "loading" | "failed" | "empty" | "ready"
    readonly property string view: info.state === "ready" ? (info.tableCount === 0 ? "empty" : "ready") : info.state === "failed" ? "failed" : "loading"
    readonly property Item edit: view === "ready" ? tableList : view === "failed" ? retryButton : stateText
    readonly property alias tableList: tableList
    readonly property alias relationList: relationList
    readonly property alias retryButton: retryButton
    readonly property alias canvas: scroller
    readonly property alias svgButton: svgBtn
    readonly property alias pngButton: pngBtn
    // Box metrics in diagram units (the controller's, so the layout and the drawing agree).
    readonly property var metrics: info.metrics ?? ({
            "header": 0,
            "row": 0,
            "pad": 0
        })
    property real zoom: 1
    property string selected: ""
    property string lastAnnouncement: ""
    // fit() was asked for before the canvas had a size (the first load lays it out afterwards).
    property bool fitPending: false

    function say(text, assertive) {
        lastAnnouncement = text;
        root.Accessible.announce(text, assertive ? Accessible.Assertive : Accessible.Polite);
    }

    function refresh() {
        const before = info.state;
        info = diagrams.infoOf(tabId);
        if (before !== info.state && info.state === "ready") {
            fit();
            say(qsTr("Diagram of %1 loaded: %n table(s), %2 relation(s)", "", info.tableCount).arg(info.scope).arg(info.relationCount), false);
        } else if (before !== info.state && info.state === "failed") {
            say(info.message, true);
        }
    }

    function setZoom(value) {
        zoom = Math.max(0.1, Math.min(2, value));
    }

    // The whole diagram in the view (never enlarged past 100%).
    function fit() {
        if (!info.width || !info.height)
            return;
        fitPending = scroller.width <= 0 || scroller.height <= 0;
        if (fitPending)
            return;
        setZoom(Math.min(1, scroller.width / info.width, scroller.height / info.height));
        scroller.contentX = 0;
        scroller.contentY = 0;
    }

    // Marks a table and brings its box to the middle of the canvas.
    function select(name) {
        selected = name;
        for (const t of info.tables) {
            if (t.name === name) {
                scroller.contentX = Math.max(0, Math.min(scroller.contentWidth - scroller.width, (t.x + t.width / 2) * zoom - scroller.width / 2));
                scroller.contentY = Math.max(0, Math.min(scroller.contentHeight - scroller.height, (t.y + t.height / 2) * zoom - scroller.height / 2));
                break;
            }
        }
    }

    function saveAs(format) {
        pickerLoader.format = format;
        if (pickerLoader.item)
            openPicker(pickerLoader.item);
        else
            pickerLoader.active = true; // onLoaded opens it
    }

    // Filters and name are set at every open: the same dialog serves SVG and PNG.
    function openPicker(picker) {
        const format = pickerLoader.format;
        picker.nameFilters = format === "svg" ? [qsTr("SVG image (*.svg)")] : [qsTr("PNG image (*.png)")];
        picker.currentFolder = "";
        picker.selectedFile = root.diagrams.defaultUrl(root.tabId, format);
        picker.open();
    }

    function write(format, url) {
        if (format === "svg") {
            const result = diagrams.exportSvg(tabId, url.toString());
            if (!result.started)
                say(result.message, true);
            return;
        }
        // The grab happens here (it needs the scene graph); the encode and the write do not.
        const target = url.toString();
        const started = sheet.grabToImage(result => {
            const r = diagrams.exportPng(tabId, target, result.image);
            if (!r.started)
                say(r.message, true);
        }, Qt.size(Math.ceil(sheet.width), Math.ceil(sheet.height)));
        if (!started)
            say(qsTr("The diagram is too large to export as a PNG. Export it as SVG instead."), true);
    }

    Component.onCompleted: {
        diagrams.load(tabId);
        refresh();
    }

    onViewChanged: {
        const lost = !root.Window.activeFocusItem || root.Window.activeFocusItem === root.Window.contentItem;
        if (lost || root.activeFocus)
            Qt.callLater(() => root.edit.forceActiveFocus(Qt.OtherFocusReason));
    }

    Connections {
        target: root.diagrams

        function onChanged(id) {
            if (id === root.tabId)
                root.refresh();
        }

        function onExported(id, path, message) {
            if (id === root.tabId)
                root.say(message === "" ? qsTr("Diagram saved to %1").arg(path) : message, message !== "");
        }
    }

    Rectangle {
        anchors.fill: parent
        color: Theme.bgCanvas
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        HeaderBand {
            id: band

            Layout.fillWidth: true
            implicitHeight: bar.implicitHeight + Theme.spacing * 2
            colorIndex: root.colorIndex

            Rectangle {
                anchors.bottom: parent.bottom
                width: parent.width
                height: 1
                color: Theme.borderDefault
            }

            Flow {
                id: bar

                anchors.left: parent.left
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                anchors.leftMargin: Theme.spacing * 2
                anchors.rightMargin: Theme.spacing * 2
                spacing: Theme.spacing * 2

                Accessible.role: Accessible.ToolBar
                Accessible.name: qsTr("Diagram actions")

                Text {
                    height: zoomOut.height
                    verticalAlignment: Text.AlignVCenter
                    text: root.info.scope ? qsTr("Diagram of %1").arg(root.info.scope) : qsTr("Diagram")
                    font.pointSize: Theme.fontSize
                    font.bold: true
                    color: band.ink

                    Accessible.role: Accessible.StaticText
                    Accessible.name: text
                }

                QButton {
                    id: zoomOut
                    tintInk: band.controlInk

                    text: qsTr("Zoom out")
                    iconGlyph: Icons.minus
                    enabled: root.view === "ready"
                    Accessible.description: qsTr("Makes the diagram smaller. Same as the minus key in the diagram.")
                    onClicked: root.setZoom(root.zoom / 1.25)
                }

                QButton {
                    id: zoomIn
                    tintInk: band.controlInk

                    text: qsTr("Zoom in")
                    iconGlyph: Icons.plus
                    enabled: root.view === "ready"
                    Accessible.description: qsTr("Makes the diagram larger. Same as the plus key in the diagram.")
                    onClicked: root.setZoom(root.zoom * 1.25)
                }

                QButton {
                    id: fitBtn
                    tintInk: band.controlInk

                    text: qsTr("Fit")
                    enabled: root.view === "ready"
                    Accessible.description: qsTr("Shows the whole diagram. Same as the 0 key in the diagram.")
                    onClicked: root.fit()
                }

                QButton {
                    id: svgBtn
                    tintInk: band.controlInk

                    text: qsTr("Export SVG")
                    iconGlyph: Icons.download
                    enabled: root.view === "ready"
                    onClicked: root.saveAs("svg")
                }

                QButton {
                    id: pngBtn
                    tintInk: band.controlInk

                    text: qsTr("Export PNG")
                    iconGlyph: Icons.download
                    enabled: root.view === "ready"
                    onClicked: root.saveAs("png")
                }

                Text {
                    height: zoomOut.height
                    verticalAlignment: Text.AlignVCenter
                    visible: root.view === "ready" && (root.info.skipped ?? []).length > 0
                    text: qsTr("%n table(s) left out", "", (root.info.skipped ?? []).length)
                    font.pointSize: Theme.fontSize
                    color: band.mutedInk
                    Accessible.role: Accessible.StaticText
                    Accessible.name: qsTr("%n table(s) could not be read and are left out: %1", "", (root.info.skipped ?? []).length).arg((root.info.skipped ?? []).join(", "))
                }

                Text {
                    height: zoomOut.height
                    verticalAlignment: Text.AlignVCenter
                    visible: root.view === "ready"
                    text: Math.round(root.zoom * 100) + "%"
                    font.pointSize: Theme.fontSize
                    color: band.mutedInk
                    Accessible.ignored: true
                }
            }
        }

        // Loading, empty and failed states.
        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: root.view !== "ready"

            ColumnLayout {
                anchors.centerIn: parent
                width: Math.min(parent.width - Theme.spacing * 8, Theme.controlHeight * 14)
                spacing: Theme.spacing * 2

                Text {
                    id: stateText

                    Layout.fillWidth: true
                    activeFocusOnTab: true
                    visible: root.view === "loading" || root.view === "empty"
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WordWrap
                    text: root.view === "empty" ? qsTr("This schema has no tables to draw.") : qsTr("Reading the tables… %1").arg(root.info.progress ?? "")
                    font.pointSize: Theme.fontSize
                    color: Theme.fgMuted

                    Accessible.role: Accessible.StaticText
                    Accessible.name: text
                    Accessible.focusable: true
                }

                ErrorPanel {
                    id: errorPanel

                    Layout.fillWidth: true
                    visible: root.view === "failed"
                    message: root.info.message ?? ""
                    detail: root.info.detail ?? ""
                }

                QButton {
                    id: retryButton

                    Layout.alignment: Qt.AlignHCenter
                    visible: root.view === "failed"
                    text: qsTr("Try again")
                    onClicked: {
                        root.diagrams.reload(root.tabId);
                        root.refresh();
                    }
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: root.view === "ready"
            spacing: 0

            // The canvas: for the eyes. Dragging pans (Flickable); the list has the same content.
            Item {
                Layout.fillWidth: true
                Layout.fillHeight: true

                FocusRing {
                    shown: scroller.activeFocus
                    inset: true
                }

            Flickable {
                id: scroller

                anchors.fill: parent
                clip: true
                activeFocusOnTab: true
                contentWidth: sheet.width * root.zoom
                contentHeight: sheet.height * root.zoom
                boundsBehavior: Flickable.StopAtBounds
                onWidthChanged: if (root.fitPending)
                    Qt.callLater(root.fit)
                onHeightChanged: if (root.fitPending)
                    Qt.callLater(root.fit)

                Accessible.role: Accessible.Graphic
                Accessible.name: qsTr("Diagram canvas")
                Accessible.description: qsTr("A drawing of %n table(s) and their relations. Use the list next to it to read them. Arrow keys move, plus and minus zoom, 0 fits.", "", root.info.tableCount ?? 0)
                Accessible.focusable: true

                T.ScrollBar.vertical: QScrollBar {}
                T.ScrollBar.horizontal: QScrollBar {}

                Keys.onPressed: event => {
                    const step = Theme.controlHeight * 2;
                    event.accepted = true;
                    if (event.key === Qt.Key_Down)
                        contentY = Math.max(0, Math.min(contentHeight - height, contentY + step));
                    else if (event.key === Qt.Key_Up)
                        contentY = Math.max(0, Math.min(contentHeight - height, contentY - step));
                    else if (event.key === Qt.Key_Right)
                        contentX = Math.max(0, Math.min(contentWidth - width, contentX + step));
                    else if (event.key === Qt.Key_Left)
                        contentX = Math.max(0, Math.min(contentWidth - width, contentX - step));
                    else if (event.key === Qt.Key_Plus || event.key === Qt.Key_Equal)
                        root.setZoom(root.zoom * 1.25);
                    else if (event.key === Qt.Key_Minus)
                        root.setZoom(root.zoom / 1.25);
                    else if (event.key === Qt.Key_0)
                        root.fit();
                    else
                        event.accepted = false;
                }

                WheelHandler {
                    acceptedModifiers: Qt.ControlModifier
                    onWheel: event => root.setZoom(root.zoom * (event.angleDelta.y > 0 ? 1.1 : 1 / 1.1))
                }

                // The unscaled drawing (what PNG saves); `zoom` scales it as a whole.
                Item {
                    width: sheet.width * root.zoom
                    height: sheet.height * root.zoom

                    Item {
                        id: sheet

                        width: root.info.width ?? 0
                        height: root.info.height ?? 0
                        scale: root.zoom
                        transformOrigin: Item.TopLeft

                        Rectangle {
                            anchors.fill: parent
                            color: Theme.bgCanvas
                        }

                        // The relations: one static drawing, not an item per line.
                        Canvas {
                            id: lines

                            anchors.fill: parent
                            // shortcut: raster canvas scaled with the sheet, soft at zoom > 100%;
                            // redraw at the zoom if it matters.
                            onPaint: {
                                const ctx = getContext("2d");
                                ctx.clearRect(0, 0, width, height);
                                ctx.strokeStyle = String(Theme.borderStrong);
                                ctx.lineWidth = 1.5;
                                ctx.beginPath();
                                for (const e of root.info.edges ?? []) {
                                    ctx.moveTo(e.x1, e.y1);
                                    ctx.lineTo(e.x2, e.y2);
                                }
                                ctx.stroke();
                            }

                            Connections {
                                target: root

                                function onInfoChanged() {
                                    lines.requestPaint();
                                }
                            }
                        }

                        Repeater {
                            model: root.info.tables ?? []

                            delegate: Rectangle {
                                id: box

                                required property var modelData

                                x: modelData.x
                                y: modelData.y
                                width: modelData.width
                                height: modelData.height
                                color: Theme.bgSurface
                                radius: Theme.radius
                                border.width: root.selected === modelData.name ? Theme.focusRingWidth : Theme.borderWidth
                                border.color: root.selected === modelData.name ? Theme.accent : Theme.borderStrong

                                Accessible.ignored: true

                                Rectangle {
                                    width: parent.width
                                    height: root.metrics.header
                                    color: Theme.bgRaised
                                    radius: Theme.radius

                                    Text {
                                        anchors.fill: parent
                                        anchors.leftMargin: root.metrics.pad
                                        verticalAlignment: Text.AlignVCenter
                                        elide: Text.ElideRight
                                        text: box.modelData.name
                                        font.pointSize: Theme.fontSize
                                        font.bold: true
                                        color: Theme.fgDefault
                                    }
                                }

                                Column {
                                    y: root.metrics.header
                                    width: parent.width

                                    Repeater {
                                        model: box.modelData.shownColumns

                                        delegate: Item {
                                            id: cell

                                            required property var modelData

                                            width: box.width
                                            height: root.metrics.row

                                            Text {
                                                anchors.left: parent.left
                                                anchors.leftMargin: root.metrics.pad
                                                anchors.right: kind.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                elide: Text.ElideRight
                                                text: (cell.modelData.primaryKey ? qsTr("PK") + " " : cell.modelData.foreignKey ? qsTr("FK") + " " : "") + cell.modelData.name
                                                font.pointSize: Theme.fontSize
                                                font.bold: cell.modelData.primaryKey
                                                color: Theme.fgDefault
                                            }

                                            Text {
                                                id: kind

                                                anchors.right: parent.right
                                                anchors.rightMargin: root.metrics.pad
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: Math.min(implicitWidth, box.width / 3)
                                                elide: Text.ElideRight
                                                text: cell.modelData.type
                                                font.pointSize: Theme.fontSize
                                                color: Theme.fgMuted
                                            }
                                        }
                                    }

                                    Text {
                                        visible: box.modelData.hidden > 0
                                        height: root.metrics.row
                                        leftPadding: root.metrics.pad
                                        text: qsTr("+%1 more").arg(box.modelData.hidden)
                                        font.pointSize: Theme.fontSize
                                        color: Theme.fgMuted
                                    }
                                }
                            }
                        }
                    }
                }
            }
            }

            Rectangle {
                Layout.fillHeight: true
                width: 1
                color: Theme.borderDefault
            }

            // The equivalent of the canvas for the keyboard and the screen reader.
            ColumnLayout {
                Layout.fillHeight: true
                // A layout fills by default: it would leave the canvas with no width.
                Layout.fillWidth: false
                Layout.preferredWidth: Math.min(Theme.controlHeight * 12, root.width / 2)
                spacing: 0

                Heading {
                    Layout.fillWidth: true
                    Layout.margins: Theme.spacing
                    level: 2
                    text: qsTr("Tables (%1)").arg(root.info.tableCount ?? 0)
                }

                ListView {
                    id: tableList

                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.preferredHeight: 1
                    clip: true
                    activeFocusOnTab: true
                    keyNavigationEnabled: true
                    currentIndex: 0
                    model: root.info.tables ?? []
                    boundsBehavior: Flickable.StopAtBounds

                    Accessible.role: Accessible.List
                    Accessible.name: qsTr("Tables")
                    Accessible.description: qsTr("Up and Down choose a table; it is marked in the diagram.")

                    T.ScrollBar.vertical: QScrollBar {}

                    onCurrentIndexChanged: {
                        const t = (root.info.tables ?? [])[currentIndex];
                        if (t && root.view === "ready")
                            root.select(t.name);
                    }

                    delegate: Rectangle {
                        id: item

                        required property var modelData
                        required property int index

                        width: ListView.view.width
                        height: label.implicitHeight + Theme.spacing * 2
                        color: ListView.isCurrentItem ? Theme.bgHover : "transparent"

                        Accessible.role: Accessible.ListItem
                        Accessible.name: modelData.text
                        Accessible.selected: ListView.isCurrentItem

                        FocusRing {
                            shown: tableList.activeFocus && item.ListView.isCurrentItem
                            inset: true
                        }

                        Text {
                            id: label

                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                            anchors.margins: Theme.spacing
                            wrapMode: Text.WordWrap
                            text: item.modelData.text
                            font.pointSize: Theme.fontSize
                            color: Theme.fgDefault
                            Accessible.ignored: true
                        }

                        MouseArea {
                            anchors.fill: parent
                            onClicked: {
                                tableList.currentIndex = item.index;
                                tableList.forceActiveFocus();
                            }
                        }
                    }
                }

                Heading {
                    Layout.fillWidth: true
                    Layout.margins: Theme.spacing
                    level: 2
                    text: qsTr("Relations (%1)").arg(root.info.relationCount ?? 0)
                }

                ListView {
                    id: relationList

                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.preferredHeight: 1
                    clip: true
                    activeFocusOnTab: true
                    keyNavigationEnabled: true
                    model: root.info.relations ?? []
                    boundsBehavior: Flickable.StopAtBounds

                    Accessible.role: Accessible.List
                    Accessible.name: qsTr("Relations")
                    Accessible.description: qsTr("Each foreign key as a sentence. Enter marks the table that holds it.")

                    T.ScrollBar.vertical: QScrollBar {}

                    Keys.onReturnPressed: {
                        const r = (root.info.relations ?? [])[currentIndex];
                        if (r)
                            root.select(r.from);
                    }

                    delegate: Rectangle {
                        id: rel

                        required property var modelData
                        required property int index

                        width: ListView.view.width
                        height: relLabel.implicitHeight + Theme.spacing * 2
                        color: ListView.isCurrentItem ? Theme.bgHover : "transparent"

                        Accessible.role: Accessible.ListItem
                        Accessible.name: modelData.drawn ? modelData.text : modelData.text + ", " + qsTr("outside this diagram")
                        Accessible.selected: ListView.isCurrentItem

                        FocusRing {
                            shown: relationList.activeFocus && rel.ListView.isCurrentItem
                            inset: true
                        }

                        Text {
                            id: relLabel

                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                            anchors.margins: Theme.spacing
                            wrapMode: Text.WordWrap
                            text: rel.modelData.text
                            font.pointSize: Theme.fontSize
                            color: rel.modelData.drawn ? Theme.fgDefault : Theme.fgMuted
                            Accessible.ignored: true
                        }

                        MouseArea {
                            anchors.fill: parent
                            onClicked: {
                                relationList.currentIndex = rel.index;
                                relationList.forceActiveFocus();
                                root.select(rel.modelData.from);
                            }
                        }
                    }
                }
            }
        }
    }

    // Loaded on demand so QtQuick.Dialogs stays off the startup path.
    Loader {
        id: pickerLoader

        property string format: "svg"

        active: false
        source: "ErDiagramFilePicker.qml"
        onLoaded: {
            item.accepted.connect(() => root.write(pickerLoader.format, item.selectedFile));
            root.openPicker(item);
        }
    }
}
