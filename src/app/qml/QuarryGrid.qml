pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Quarry.Controls

// The results grid (H1.7): a virtualized TableView over a ResultTableModel with a sticky header,
// one tab stop for the grid and another for "Fetch all", a rectangular selection (cell, range, row,
// column or everything), keyboard navigation, copy as TSV and resizable columns.
//
// Keys (the grid has the focus):
//   arrows move; Home / End first / last column of the row; Ctrl+Home / Ctrl+End first / last cell;
//   PageUp / PageDown a page of rows; Shift with any of them extends the selection from the anchor;
//   Ctrl+A everything; Shift+Space the row; Ctrl+Space the column;
//   Mod+C copies the selection as TSV, Mod+Shift+C with a row of column names;
//   Alt+Shift+Left / Right narrows / widens the column of the current cell; Esc stops "Fetch all".
//
// Data tabs (H2): with `edits` the grid shows the pending changes and edits cells. F2 or Enter
// edits the current cell, a printable key replaces its content; Enter commits and moves down,
// Tab / Shift+Tab commit and move right / left, Esc cancels. Row status ("Modified", "New",
// "Deleted") is a chip in the first column and a changed cell has a pencil: text and icon, never
// colour alone. Insert, delete, set NULL, undo and redo are functions the commands call.
//
// Row numbers sit on the left: a click selects the row (Shift extends), and the corner above them
// selects everything. A click on a column title (or Enter / Space on the header, one tab stop before
// the grid; Left / Right choose the column) selects the column; it never sorts.
//
// Sorting (data tabs, H11 phase 2): with `sortable`, `requestSort(column)` (the column menu calls it)
// asks for `sortRequested(columnName)`; the owner cycles ascending -> descending -> none on the server
// and tells the grid which column is sorted (`sortColumnName`, `sortDescending`). The indicator is
// an arrow icon and the header cell says "sorted ascending / descending" in its description: never
// the icon alone. A drag on the edge of a header resizes and never sorts.
//
// Reading the table again (data tabs): a filter, an order, F5 or "Rows to load" keep the old rows,
// header and scroll on show, dimmed, with "Reloading…" under the grid and every change refused, until
// the first batch of the new read replaces them in one step (ResultTableModel::stale). A failed or
// cancelled read leaves them as they were. The first read of a table has no old rows: the empty rows
// below are its placeholder, and "no rows" is only said once the read has ended with none.
//
// Filler cells: empty rows below the last row and an empty column (and header cell) right of the last
// column complete the viewport, striped like the real ones (see `filler`). They are not data.
//
// Screen readers (ARCHITECTURE section 13, plan B): Qt Quick has no table interface, so the grid
// is one item with the Table role, and every cell move says "Row X of N, <column>: <value>" with
// Accessible.announce, debounced so a held key does not flood the reader. Cells and headers are
// ignored by the accessibility tree.
FocusScope {
    id: root

    required property ResultTableModel results
    // The TableEditModel of a data tab, null for a query result.
    property var edits: null
    // QueryController and the editor tab the rows belong to: needed to copy in other formats.
    property var queries: null
    property string queryTabId: ""
    // The DataTab around the grid, for filtering, ordering and navigating; null for a query result.
    property var dataTab: null
    readonly property alias cellMenu: cellMenuLoader.item
    readonly property bool editable: edits !== null && edits.editable
    // Rows the grid navigates: the base rows plus the new ones.
    readonly property int rowCount: edits ? edits.rows : results.rows
    property bool editing: false
    property int editRow: 0
    property int editColumn: 0
    // The cell editor, only while a cell is being edited.
    readonly property var editor: editorLoader.item
    // The first column carries the row status chip in a data tab, only while something is pending.
    readonly property real gutterWidth: edits && edits.pendingCount > 0 ? Math.max(mModified.advanceWidth, mNew.advanceWidth, mDeleted.advanceWidth) + mIcon.advanceWidth + Theme.spacing * 3 : 0
    // Row numbers on the left (outside the table, so they do not scroll sideways); its corner selects all.
    readonly property real charWidth: metrics.advanceWidth
    readonly property real rowNumberWidth: Math.ceil(String(Math.max(rowCount, 1)).length * metrics.advanceWidth) + Theme.spacing * 3
    // The statement is still running: no "no rows" message yet.
    property bool running: false
    // The table is being read again and the rows on show are the old ones (they stay, dimmed and
    // read-only, until the first batch of the new read replaces them in one step).
    readonly property bool reloading: results.stale
    // The read ended with no rows: only then the empty state is said (in words).
    readonly property bool emptyShown: results.columns > 0 && rowCount === 0 && !running
    // Sorting from the header (see above). `sortKeys` holds [{column, descending}] for multi-sort;
    // `sortColumnName` / `sortDescending` remain as a fallback for single-column callers.
    property bool sortable: false
    property string sortColumnName: ""
    property bool sortDescending: false
    property var sortKeys: []
    // Active column filters [{column, op, value}] so filtered column headers can show an indicator.
    property var columnFilters: []
    // The column the header's keyboard focus is on.
    property int headerColumn: 0
    // The column the current cell goes back to when the rows are read again (a sort keeps it).
    property int pendingColumn: -1
    // When a header edge was last dragged: a drag never counts as a click on the title.
    property real lastResizeAt: 0
    // Foreign keys of a data tab (H11 phase 4): {columnName: "Foreign key to customers.id"}.
    property var linkColumns: ({})
    // The pointer is on the arrow of a foreign key cell.
    property bool overLink: false
    onGutterWidthChanged: table.forceLayout()
    onLinkColumnsChanged: table.forceLayout()
    // Tab toggles a transposed view (fields on the left, one column per selected row) over the
    // table viewport (enabled on data tabs).
    property bool transposable: false
    property bool transposed: false
    property int transposedStartRow: 0
    property int transposedEndRow: 0
    readonly property var transposedView: transposedLoader.item

    // The current cell and the anchor the selection grows from.
    property int currentRow: 0
    property int currentColumn: 0
    property int anchorRow: 0
    property int anchorColumn: 0
    // Inclusive rectangle of selected cells.
    property var selection: ({
            "top": 0,
            "left": 0,
            "bottom": 0,
            "right": 0
        })
    readonly property double selectedCells: rowCount > 0 && results.columns > 0 ? (selection.bottom - selection.top + 1) * (selection.right - selection.left + 1) : 0
    // Widths the user set, by column (object); the rest comes from the sample of the first rows.
    property var userWidths: ({})
    property int sampleRevision: 0
    // The last thing sent to the screen reader (tests read it).
    property string lastAnnouncement: ""
    // A short message in place of the counter (copy refused); cleared when the selection changes.
    property string notice: ""
    readonly property int rowHeight: Theme.controlHeight
    readonly property int minColumnWidth: Theme.controlHeight * 2
    readonly property int maxSampleWidth: Theme.controlHeight * 10
    readonly property int loadAheadRows: 100
    readonly property alias body: body
    readonly property alias tableView: table
    readonly property alias verticalBar: vbar
    readonly property alias horizontalBar: hbar
    readonly property alias fetchButton: gridFooter.fetchButton
    readonly property alias emptyLabel: emptyText
    readonly property alias reloadingLabel: gridFooter.reloadingText
    // The cells that are not data (see "Filler cells" below).
    readonly property alias filler: filler
    readonly property alias belowRows: belowRepeater
    readonly property alias rightRows: rightRepeater
    readonly property alias lineMarks: lineRepeater
    readonly property alias headerFiller: gridHeader.headerFiller
    readonly property alias header: gridHeader.headerRow
    readonly property alias rowNumbers: rowNumbers
    readonly property alias corner: gridHeader.corner
    readonly property alias headerFocus: gridHeader.headerFocus
    readonly property string counterText: {
        const n = results.rows;
        const rows = n === 1 ? qsTr("1 row") : qsTr("%1 rows").arg(n.toLocaleString(Qt.locale(), "f", 0));
        if (results.fetchingAll)
            return qsTr("%1, loading all rows…").arg(rows);
        if (results.moreAvailable)
            return qsTr("%1, more available").arg(rows);
        if (results.truncated)
            return qsTr("%1, not all loaded").arg(rows);
        return rows;
    }

    function clamp(value, low, high) {
        return Math.max(low, Math.min(high, value));
    }

    // Everything sent to the screen reader (tests listen to it).
    signal announced(string text, bool assertive)
    // A header was clicked or Enter was pressed on it (sortable grids only).
    // The arrow of a foreign key cell (or Ctrl+click on the cell); the current cell is that one.
    signal linkRequested(int column)
    signal sortRequested(string column)
    // The downward triangle in a column header was activated (or keyboard menu key on header).
    signal columnMenuRequested(int columnIndex, Item anchorItem)
    // A column title dragged away from the header (sortable grids), in scene coordinates.
    signal columnDragged(string column, point at)
    signal columnDropped(point at)

    function sortInfoOf(name) {
        if (!sortable || name === "")
            return null;
        if (sortKeys && sortKeys.length > 0) {
            for (let i = 0; i < sortKeys.length; ++i) {
                if (sortKeys[i].column === name)
                    return {
                        "order": i + 1,
                        "descending": !!sortKeys[i].descending,
                        "multiple": sortKeys.length > 1
                    };
            }
            return null;
        }
        if (name === sortColumnName)
            return {
                "order": 1,
                "descending": sortDescending,
                "multiple": false
            };
        return null;
    }

    function columnHasFilter(name) {
        if (!columnFilters || name === "")
            return false;
        for (let i = 0; i < columnFilters.length; ++i) {
            if (columnFilters[i].column === name)
                return true;
        }
        return false;
    }

    // "sorted ascending", "sorted descending" or "not sorted", for a column.
    function sortStateText(column) {
        if (!sortable)
            return "";
        const name = results.columnName(column);
        const info = sortInfoOf(name);
        if (!info)
            return qsTr("not sorted");
        return info.descending ? qsTr("sorted descending") : qsTr("sorted ascending");
    }

    function requestSort(column) {
        if (!sortable || column < 0 || column >= results.columns)
            return;
        sortRequested(results.columnName(column));
    }

    function announceHeader() {
        announce(qsTr("Column %1, %2").arg(results.columnName(headerColumn)).arg(sortStateText(headerColumn)), false);
    }

    function announce(text, assertive) {
        // A cell description still waiting for its 120 ms (a key pressed just before) is stale once
        // something more specific is said (editing, undo, a refused action): it would be read after it
        // and replace it.
        announceTimer.stop();
        lastAnnouncement = text;
        root.Accessible.announce(text, assertive ? Accessible.Assertive : Accessible.Polite);
        announced(text, assertive);
    }

    // Width of a column: what the user set, or what its header and the first rows need.
    function widthOf(column) {
        const set = userWidths[column];
        if (set !== undefined)
            return set;
        void sampleRevision;
        const badgeExtra = results.columnTypeKind(column) !== "" ? Math.ceil(badgeMetrics.advanceWidth) + Theme.spacing : 0;
        const menuExtra = sortable ? Theme.controlHeight : 0;
        const linkExtra = linkColumns[results.columnName(column)] !== undefined ? Math.ceil(mIcon.advanceWidth) + Theme.spacing : 0;
        return clamp(Math.ceil(results.sampleChars(column) * metrics.advanceWidth) + Theme.spacing * 4 + badgeExtra + menuExtra + linkExtra, minColumnWidth, maxSampleWidth) + (column === 0 ? gutterWidth : 0);
    }

    function setWidth(column, width) {
        const widths = Object.assign({}, userWidths);
        widths[column] = clamp(Math.round(width), minColumnWidth, Theme.controlHeight * 40);
        userWidths = widths;
        table.forceLayout();
    }

    function setSelection(top, left, bottom, right) {
        selection = {
            "top": top,
            "left": left,
            "bottom": bottom,
            "right": right
        };
    }

    function cellDescription() {
        let text = qsTr("Row %1 of %2, %3: %4").arg(currentRow + 1).arg(rowCount).arg(results.columnName(currentColumn)).arg(edits ? edits.cellText(currentRow, currentColumn) : results.cellText(currentRow, currentColumn));
        const state = edits ? edits.cellStateText(currentRow, currentColumn) : "";
        if (state !== "")
            text += ", " + state;
        const link = linkColumns[results.columnName(currentColumn)];
        if (link !== undefined)
            text += ", " + link;
        if (sortable && sortInfoOf(results.columnName(currentColumn)) !== null)
            text += ", " + sortStateText(currentColumn);
        if (selectedCells > 1)
            text += ", " + qsTr("%1 cells selected").arg(selectedCells.toLocaleString(Qt.locale(), "f", 0));
        return text;
    }

    function resetSelection() {
        transposed = false;
        // The result being replaced has no columns for a moment: the column waits for the new ones.
        const keep = results.columns > 0 ? Math.max(0, Math.min(pendingColumn, results.columns - 1)) : 0;
        if (results.columns > 0)
            pendingColumn = -1;
        currentRow = 0;
        currentColumn = keep;
        anchorRow = 0;
        anchorColumn = keep;
        setSelection(0, keep, 0, keep);
        userWidths = ({});
        table.contentX = 0;
        table.contentY = 0;
        table.forceLayout();
    }

    // Moves the current cell; `extend` keeps the anchor and selects the rectangle to it.
    function moveTo(row, column, extend) {
        if (rowCount === 0 || results.columns === 0)
            return;
        currentRow = clamp(row, 0, rowCount - 1);
        currentColumn = clamp(column, 0, results.columns - 1);
        if (!extend) {
            anchorRow = currentRow;
            anchorColumn = currentColumn;
        }
        setSelection(Math.min(anchorRow, currentRow), Math.min(anchorColumn, currentColumn), Math.max(anchorRow, currentRow), Math.max(anchorColumn, currentColumn));
        table.positionViewAtCell(Qt.point(currentColumn, currentRow), TableView.Contain);
        announceTimer.restart();
    }

    // A whole row picked by its number; `extend` grows the selection from the anchor row.
    function selectRowAt(row, extend) {
        if (rowCount === 0 || results.columns === 0)
            return;
        currentRow = clamp(row, 0, rowCount - 1);
        if (!extend)
            anchorRow = currentRow;
        anchorColumn = 0;
        setSelection(Math.min(anchorRow, currentRow), 0, Math.max(anchorRow, currentRow), results.columns - 1);
        table.positionViewAtRow(currentRow, TableView.Contain);
        announceTimer.restart();
    }

    function selectColumn(column) {
        if (rowCount === 0)
            return;
        currentColumn = clamp(column, 0, results.columns - 1);
        anchorRow = 0;
        anchorColumn = currentColumn;
        setSelection(0, currentColumn, rowCount - 1, currentColumn);
        announceTimer.restart();
    }

    function selectAll() {
        if (rowCount === 0 || results.columns === 0)
            return;
        anchorRow = 0;
        anchorColumn = 0;
        setSelection(0, 0, rowCount - 1, results.columns - 1);
        announceTimer.restart();
    }

    function scheduleAnnounce() {
        announceTimer.restart();
    }

    function toggleTransposed() {
        actions.toggleTransposed();
    }

    function handleKey(event) {
        actions.handleKey(event);
    }

    function selectRow() {
        actions.selectRow();
    }

    function copySelection(withHeader) {
        actions.copySelection(withHeader);
    }

    // `atCell`: opened from the keyboard, so under the current cell rather than at the pointer.
    function openCellMenu(atCell) {
        cellMenuLoader.active = true;
        cellMenuLoader.item.openFor(atCell ? table.itemAtCell(Qt.point(currentColumn, currentRow)) : null);
    }

    function paste(emptyAsNull) {
        actions.paste(emptyAsNull);
    }

    function fillSelection() {
        actions.fillSelection();
    }

    function setDefault() {
        actions.setDefault();
    }

    function copyAs(format, top, left, bottom, right, header) {
        actions.copyAs(format, top, left, bottom, right, header);
    }

    // Every loaded row and column.
    function copyAll(format) {
        actions.copyAs(format, 0, 0, rowCount - 1, results.columns - 1, true);
    }

    function resizeColumn(column, delta) {
        actions.resizeColumn(column, delta);
    }

    function pageRows() {
        return Math.max(1, Math.floor(table.height / rowHeight) - 1);
    }

    // Loads the next page when the view gets close to the end (the model does not offer
    // fetchMore to the TableView: see ResultTableModel::loadMore).
    function loadAhead() {
        // A page smaller than the look-ahead (a data tab set to 50 rows) must not load the next one at once.
        const ahead = Math.min(loadAheadRows, Math.floor(results.pageRows() / 4));
        if (results.moreAvailable && !results.fetching && table.bottomRow >= results.rows - ahead)
            results.loadMore();
    }

    // ---- editing (data tabs) ---------------------------------------------------------------------

    // The logic lives in QuarryGridActions; these are the entry points the commands and tests call.
    function startEdit(typed) {
        return actions.startEdit(typed);
    }

    function finishEdit(commit, dRow, dColumn, refocus) {
        actions.finishEdit(commit, dRow, dColumn, refocus);
    }

    function insertRow() {
        actions.insertRow();
    }

    function duplicateRow() {
        actions.duplicateRow();
    }

    function deleteSelected() {
        actions.deleteSelected();
    }

    function setNull() {
        actions.setNull();
    }

    function undo() {
        actions.undo();
    }

    function redo() {
        actions.redo();
    }

    QuarryGridActions {
        id: actions

        grid: root
    }

    onResultsChanged: resetSelection()
    onSelectionChanged: notice = ""

    Connections {
        target: root.results

        // A new result (also an empty one): back to the first cell.
        function onColumnsChanged() {
            root.resetSelection();
        }

        function onSampleChanged() {
            root.sampleRevision++;
            table.forceLayout();
        }

        function onRowsChanged() {
            root.loadAhead();
        }

        function onStateChanged() {
            root.loadAhead();
            if (root.results.fetchingAll && !fetchState.active) {
                fetchState.active = true;
                root.announce(qsTr("Loading all rows"), false);
            } else if (!root.results.fetchingAll && fetchState.active) {
                fetchState.active = false;
                if (root.results.moreAvailable)
                    root.announce(qsTr("Stopped. %1 rows loaded").arg(root.results.rows.toLocaleString(Qt.locale(), "f", 0)), false);
                else
                    root.announce(qsTr("All %1 rows loaded").arg(root.results.rows.toLocaleString(Qt.locale(), "f", 0)), false);
            }
            // The button goes away with the last page: the focus stays in the grid.
            if (!root.results.moreAvailable && !root.results.fetchingAll && gridFooter.fetchButton.activeFocus)
                body.forceActiveFocus(Qt.TabFocusReason);
        }
    }

    Connections {
        target: root.edits

        // A failed Apply names a row: select it and focus the grid.
        function onFocusRowRequested(row) {
            root.body.forceActiveFocus(Qt.OtherFocusReason);
            root.moveTo(row, 0, false);
        }
    }

    Connections {
        target: Theme

        function onMetricsChanged() {
            table.forceLayout();
        }
    }

    QtObject {
        id: fetchState

        property bool active: false
    }

    TextMetrics {
        id: mModified

        font.pointSize: Theme.fontSize
        font.bold: true
        text: qsTr("Modified")
    }

    TextMetrics {
        id: mNew

        font.pointSize: Theme.fontSize
        font.bold: true
        text: qsTr("New")
    }

    TextMetrics {
        id: mDeleted

        font.pointSize: Theme.fontSize
        font.bold: true
        text: qsTr("Deleted")
    }

    TextMetrics {
        id: mIcon

        font.family: Icons.fontFamily
        font.pointSize: Theme.fontSize * 1.1
        text: Icons.circleAlert
    }

    TextMetrics {
        id: metrics

        font.pointSize: Theme.fontSize
        text: "0"
    }

    TextMetrics {
        id: badgeMetrics

        font.family: Theme.monoFontFamily
        font.pointSize: Math.max(6, Theme.fontSize * 0.72)
        font.bold: true
        text: "A-Z"
    }

    Timer {
        id: announceTimer

        interval: 120
        onTriggered: root.announce(root.cellDescription(), false)
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true

            ColumnLayout {
                anchors.fill: parent
                spacing: 0
                visible: !root.transposed

                // The sticky header: it follows the horizontal scroll of the table and nothing else.
                // The lines between cells are the 1 px gaps (spacing) with this colour behind: a cell is
                // only a rectangle and a text.
                QuarryGridHeader {
                    id: gridHeader

                    grid: root
                }

                Item {
                    id: body

                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.minimumHeight: root.rowHeight
                    focus: true
                    activeFocusOnTab: true
                    clip: true

                    Accessible.role: Accessible.Table
                    Accessible.name: qsTr("Results grid")
                    Accessible.description: qsTr("%1 rows, %2 columns. Arrow keys move, Shift extends the selection, Ctrl+C copies, Ctrl+Shift+C copies with the column names, Alt+Shift+Left or Right resizes the column.").arg(root.rowCount).arg(root.results.columns)
                    Accessible.focusable: true

                    Keys.onPressed: event => actions.handleKey(event)
                    onActiveFocusChanged: {
                        if (activeFocus && root.rowCount > 0)
                            announceTimer.restart();
                    }

                    Rectangle {
                        anchors.fill: parent
                        color: Theme.borderDefault
                    }

                    // Filler cells: where the rows or the columns do not reach the edge of the viewport the
                    // area goes on with empty rows (below) and an empty column (right), striped like the
                    // real ones, so it is never left blank. They are not data: not in the accessibility
                    // tree, never selected, edited or focused, and no part of the model, of the selection or
                    // of the scrollable size. Only what is in the viewport exists (a few dozen items at
                    // most); with a screenful of rows there is nothing to draw. Positions are in the
                    // coordinates of the viewport, from the real rows and columns, so they follow the
                    // scroll, the zoom and the widths.
                    Item {
                        id: filler

                        // Right edge of each column in the content (the 1 px line after it included).
                        readonly property var edges: {
                            void root.sampleRevision;
                            void root.userWidths;
                            const out = [];
                            let sum = 0;
                            for (let c = 0; c < root.results.columns; ++c) {
                                sum += root.widthOf(c) + table.columnSpacing;
                                out.push(sum);
                            }
                            return out;
                        }
                        readonly property real stride: root.rowHeight + table.rowSpacing
                        readonly property real areaWidth: Math.max(0, body.width - vbar.width)
                        readonly property real areaHeight: Math.max(0, body.height - hbar.height)
                        // Where the real columns and rows end, in the viewport.
                        readonly property real endX: (edges.length > 0 ? edges[edges.length - 1] : 0) - table.contentX + root.rowNumberWidth
                        readonly property real endY: root.rowCount * stride - table.contentY
                        readonly property int screenRows: Math.ceil(areaHeight / stride) + 1
                        // Empty rows under the last one, and the real rows that have an empty column beside
                        // them; first real row on show.
                        readonly property int belowCount: endY >= areaHeight ? 0 : Math.min(screenRows + 1, Math.ceil((areaHeight - endY) / stride))
                        readonly property int firstRow: Math.floor(Math.max(0, table.contentY) / stride)
                        readonly property int rightCount: endX >= areaWidth || firstRow >= root.rowCount ? 0 : Math.min(screenRows, root.rowCount - firstRow)
                        // The lines between columns that go on through the empty rows.
                        readonly property int firstLine: {
                            let low = 0;
                            let high = edges.length;
                            while (low < high) {
                                const mid = (low + high) >> 1;
                                if (edges[mid] - table.columnSpacing - table.contentX < 0)
                                    low = mid + 1;
                                else
                                    high = mid;
                            }
                            return low;
                        }
                        readonly property int lineCount: {
                            if (belowCount === 0)
                                return 0;
                            let n = 0;
                            while (firstLine + n < edges.length && edges[firstLine + n] - table.columnSpacing - table.contentX + root.rowNumberWidth < areaWidth)
                                ++n;
                            return n;
                        }

                        width: areaWidth
                        height: areaHeight
                        clip: true
                        Accessible.ignored: true

                        Repeater {
                            id: belowRepeater

                            model: filler.belowCount

                            delegate: Rectangle {
                                required property int index

                                y: filler.endY + index * filler.stride
                                width: filler.areaWidth
                                height: root.rowHeight
                                Accessible.ignored: true
                                color: (root.rowCount + index) % 2 === 0 ? Theme.bgCanvas : Theme.bgSurface
                            }
                        }

                        Repeater {
                            id: rightRepeater

                            model: filler.rightCount

                            delegate: Rectangle {
                                required property int index

                                x: Math.max(0, filler.endX)
                                y: (filler.firstRow + index) * filler.stride - table.contentY
                                width: filler.areaWidth - x
                                height: root.rowHeight
                                Accessible.ignored: true
                                color: (filler.firstRow + index) % 2 === 0 ? Theme.bgCanvas : Theme.bgSurface
                            }
                        }

                        Repeater {
                            id: lineRepeater

                            model: filler.lineCount

                            delegate: Rectangle {
                                required property int index

                                x: filler.edges[filler.firstLine + index] - table.columnSpacing - table.contentX + root.rowNumberWidth
                                y: Math.max(0, filler.endY)
                                width: table.columnSpacing
                                height: filler.areaHeight - y
                                color: Theme.borderDefault
                                Accessible.ignored: true
                            }
                        }
                    }

                    TableView {
                        id: table

                        anchors.fill: parent
                        anchors.leftMargin: root.rowNumberWidth
                        model: root.edits ? root.edits : root.results
                        clip: true
                        // The rows on show while the table is read again: dimmed (the words "Reloading…"
                        // under the grid say it too, never the dimming alone).
                        opacity: root.reloading ? 0.55 : 1
                        reuseItems: true
                        rowSpacing: 1
                        columnSpacing: 1
                        keyNavigationEnabled: false
                        activeFocusOnTab: false
                        pointerNavigationEnabled: false
                        boundsBehavior: Flickable.StopAtBounds
                        rightMargin: vbar.width
                        bottomMargin: hbar.height
                        rowHeightProvider: () => root.rowHeight
                        columnWidthProvider: column => root.widthOf(column)
                        onBottomRowChanged: root.loadAhead()

                        ShiftWheelScroll {
                            flickable: table
                        }

                        Behavior on opacity {
                            NumberAnimation {
                                duration: Theme.animationDuration
                            }
                        }

                        T.ScrollBar.vertical: QScrollBar {
                            id: vbar
                        }

                        T.ScrollBar.horizontal: QScrollBar {
                            id: hbar
                        }

                        delegate: Rectangle {
                            id: cell

                            required property int row
                            required property int column
                            required property string display
                            required property bool isNull
                            required property int cellState
                            required property int rowState
                            readonly property bool deleted: rowState === 3
                            // A new row points nowhere yet.
                            readonly property bool linkShown: !isNull && !deleted && rowState !== 2 && root.linkColumns[root.results.columnName(column)] !== undefined
                            readonly property bool inSelection: row >= root.selection.top && row <= root.selection.bottom && column >= root.selection.left && column <= root.selection.right

                            color: inSelection ? Theme.selectionBg : cellState === 1 ? Qt.alpha(Theme.warning, 0.22) : row % 2 === 0 ? Theme.bgCanvas : Theme.bgSurface
                            border.width: row === root.currentRow && column === root.currentColumn && body.activeFocus ? Theme.focusRingWidth : 0
                            border.color: Theme.focusRing

                            // Row status of a data tab: icon and word, in the first column.
                            Row {
                                visible: cell.column === 0 && cell.rowState > 0
                                anchors.left: parent.left
                                anchors.leftMargin: Theme.spacing
                                anchors.verticalCenter: parent.verticalCenter
                                spacing: Theme.spacing
                                Accessible.ignored: true

                                Icon {
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: cell.rowState === 3 ? Icons.trash2 : cell.rowState === 2 ? Icons.plus : Icons.pencil
                                    color: cell.inSelection ? Theme.selectionFg : cell.rowState === 3 ? Theme.danger : Theme.fgDefault
                                }

                                Text {
                                    anchors.verticalCenter: parent.verticalCenter
                                    Accessible.ignored: true
                                    text: cell.rowState === 3 ? qsTr("Deleted") : cell.rowState === 2 ? qsTr("New") : qsTr("Modified")
                                    font.pointSize: Theme.fontSize
                                    font.bold: true
                                    color: cell.inSelection ? Theme.selectionFg : cell.rowState === 3 ? Theme.danger : Theme.fgDefault
                                }
                            }

                            // A foreign key: the arrow to the row it points to (the pointer handles it).
                            Icon {
                                id: linkMark

                                objectName: "linkMark"
                                visible: cell.linkShown
                                anchors.right: parent.right
                                anchors.rightMargin: Theme.spacing
                                anchors.verticalCenter: parent.verticalCenter
                                text: Icons.arrowRight
                                color: cell.inSelection ? Theme.selectionFg : Theme.accent
                                Accessible.ignored: true
                            }

                            // A changed cell: a pencil beside the text.
                            Icon {
                                id: changedMark

                                visible: cell.cellState === 1
                                anchors.right: linkMark.visible ? linkMark.left : parent.right
                                anchors.rightMargin: Theme.spacing
                                anchors.verticalCenter: parent.verticalCenter
                                text: Icons.pencil
                                color: cell.inSelection ? Theme.selectionFg : Theme.fgDefault
                            }

                            Text {
                                anchors.fill: parent
                                anchors.leftMargin: Theme.spacing + (cell.column === 0 ? root.gutterWidth : 0)
                                anchors.rightMargin: Theme.spacing + (changedMark.visible ? changedMark.width + Theme.spacing : 0) + (linkMark.visible ? linkMark.width + Theme.spacing : 0)
                                Accessible.ignored: true
                                verticalAlignment: Text.AlignVCenter
                                elide: Text.ElideRight
                                textFormat: Text.PlainText
                                text: cell.display
                                font.pointSize: Theme.fontSize
                                // NULL is the word in italics, and muted: never the colour alone.
                                font.italic: cell.isNull
                                font.strikeout: cell.deleted
                                color: cell.inSelection ? Theme.selectionFg : cell.isNull || cell.deleted ? Theme.gridNull : Theme.fgDefault
                            }
                        }
                    }

                    MouseArea {
                        id: pointer

                        function cellAt(x, y) {
                            return table.cellAtPosition(root.clamp(x, 0, table.width - vbar.width - 1) + table.contentX, root.clamp(y, 0, table.height - hbar.height - 1) + table.contentY, true);
                        }

                        // True on the arrow of a foreign key cell.
                        function onLink(x, y) {
                            const cell = cellAt(x, y);
                            const item = table.itemAtCell(cell);
                            if (!item || !item.linkShown)
                                return false;
                            const at = item.mapFromItem(pointer, x, y);
                            return at.x >= item.width - mIcon.advanceWidth - Theme.spacing * 2 && at.x <= item.width;
                        }

                        anchors.fill: table
                        hoverEnabled: true
                        cursorShape: root.overLink ? Qt.PointingHandCursor : Qt.ArrowCursor
                        // The scroll bars are not ours: left out, so their thumbs can be dragged.
                        anchors.rightMargin: vbar.width
                        anchors.bottomMargin: hbar.height
                        acceptedButtons: Qt.LeftButton | Qt.RightButton
                        preventStealing: true
                        onPressed: mouse => {
                            body.forceActiveFocus(Qt.MouseFocusReason);
                            const cell = cellAt(mouse.x, mouse.y);
                            if (cell.x < 0 || cell.y < 0)
                                return;
                            if (mouse.button === Qt.RightButton) {
                                // A click inside the selection keeps it: the menu acts on all of it.
                                const s = root.selection;
                                if (cell.y < s.top || cell.y > s.bottom || cell.x < s.left || cell.x > s.right)
                                    root.moveTo(cell.y, cell.x, false);
                                root.openCellMenu(false);
                                return;
                            }
                            root.moveTo(cell.y, cell.x, (mouse.modifiers & Qt.ShiftModifier) !== 0);
                            const item = table.itemAtCell(cell);
                            if (onLink(mouse.x, mouse.y) || ((mouse.modifiers & Qt.ControlModifier) !== 0 && item?.linkShown))
                                root.linkRequested(cell.x);
                        }
                        onDoubleClicked: mouse => {
                            if (mouse.button === Qt.LeftButton && root.edits && !onLink(mouse.x, mouse.y))
                                root.startEdit(undefined);
                        }
                        onExited: root.overLink = false
                        onPositionChanged: mouse => {
                            root.overLink = onLink(mouse.x, mouse.y);
                            if (!(pressedButtons & Qt.LeftButton) || root.overLink)
                                return;
                            const cell = cellAt(mouse.x, mouse.y);
                            if (cell.x >= 0 && cell.y >= 0)
                                root.moveTo(cell.y, cell.x, true);
                        }
                    }

                    // Row numbers: they follow the vertical scroll only; a click selects the whole row.
                    Item {
                        id: rowNumbers

                        readonly property alias repeater: numberRepeater

                        width: root.rowNumberWidth
                        height: filler.areaHeight
                        clip: true
                        Accessible.ignored: true

                        Rectangle {
                            anchors.fill: parent
                            color: Theme.borderDefault
                        }

                        Repeater {
                            id: numberRepeater

                            model: Math.max(0, Math.min(filler.screenRows, root.rowCount - filler.firstRow))

                            delegate: Rectangle {
                                id: numberCell

                                required property int index
                                readonly property int row: filler.firstRow + index
                                readonly property bool picked: row >= root.selection.top && row <= root.selection.bottom && root.selection.left === 0 && root.selection.right === root.results.columns - 1

                                y: row * filler.stride - table.contentY
                                width: rowNumbers.width - table.columnSpacing
                                height: root.rowHeight
                                color: picked ? Theme.selectionBg : Theme.bgRaised
                                Accessible.ignored: true

                                Text {
                                    anchors.fill: parent
                                    anchors.leftMargin: Theme.spacing
                                    anchors.rightMargin: Theme.spacing
                                    Accessible.ignored: true
                                    horizontalAlignment: Text.AlignRight
                                    verticalAlignment: Text.AlignVCenter
                                    text: String(numberCell.row + 1)
                                    font.pointSize: Theme.fontSize
                                    color: numberCell.picked ? Theme.selectionFg : Theme.fgMuted
                                }
                            }
                        }

                        MouseArea {
                            anchors.fill: parent
                            acceptedButtons: Qt.LeftButton
                            preventStealing: true
                            onPressed: mouse => {
                                body.forceActiveFocus(Qt.MouseFocusReason);
                                const row = Math.floor((mouse.y + table.contentY) / filler.stride);
                                if (row >= 0 && row < root.rowCount)
                                    root.selectRowAt(row, (mouse.modifiers & Qt.ShiftModifier) !== 0);
                            }
                            onPositionChanged: mouse => {
                                if (pressed)
                                    root.selectRowAt(root.clamp(Math.floor((mouse.y + table.contentY) / filler.stride), 0, root.rowCount - 1), true);
                            }
                        }
                    }

                    // The empty state is said in words over the empty rows, on a plate so the stripes do
                    // not get in the way of reading it. Only when the read has ended with no rows: while
                    // it runs the empty rows alone are the placeholder.
                    Rectangle {
                        anchors.centerIn: parent
                        width: Math.min(parent.width - Theme.spacing * 4, emptyText.implicitWidth + Theme.spacing * 4)
                        height: emptyText.implicitHeight + Theme.spacing * 2
                        visible: root.emptyShown
                        color: Theme.bgRaised
                        border.width: Theme.borderWidth
                        border.color: Theme.borderDefault
                        radius: Theme.radius

                        Text {
                            id: emptyText

                            anchors.centerIn: parent
                            width: parent.width - Theme.spacing * 4
                            text: root.edits ? qsTr("This table has no rows.") : qsTr("This query returned no rows.")
                            font.pointSize: Theme.fontSize
                            color: Theme.fgDefault
                            horizontalAlignment: Text.AlignHCenter
                            wrapMode: Text.WordWrap
                        }
                    }

                    // The cell editor: one field over the cell, following the scroll of the table. It only
                    // exists while a cell is edited, so it is not in the accessibility tree otherwise.
                    Loader {
                        id: editorLoader

                        z: 10
                        active: root.editing
                        x: {
                            void root.sampleRevision;
                            void root.userWidths;
                            let sum = 0;
                            for (let i = 0; i < root.editColumn; ++i)
                                sum += root.widthOf(i) + table.columnSpacing;
                            return sum - table.contentX + root.rowNumberWidth;
                        }
                        y: root.editRow * (root.rowHeight + table.rowSpacing) - table.contentY
                        width: root.widthOf(root.editColumn)
                        height: root.rowHeight

                        sourceComponent: QTextField {
                            implicitWidth: editorLoader.width
                            accessibleName: qsTr("Editing %1, row %2").arg(root.results.columnName(root.editColumn)).arg(root.editRow + 1)

                            Keys.onPressed: event => {
                                event.accepted = true;
                                if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter)
                                    root.finishEdit(true, 1, 0);
                                else if (event.key === Qt.Key_Tab)
                                    root.finishEdit(true, 0, 1);
                                else if (event.key === Qt.Key_Backtab)
                                    root.finishEdit(true, 0, -1);
                                else if (event.key === Qt.Key_Escape)
                                    root.finishEdit(false, 0, 0);
                                else
                                    event.accepted = false;
                            }
                            // Clicking elsewhere keeps what was typed.
                            onActiveFocusChanged: {
                                if (!activeFocus && root.editing)
                                    root.finishEdit(true, 0, 0, false);
                            }
                        }
                    }

                    FocusRing {
                        shown: body.activeFocus
                        inset: true
                    }
                }
            }

            // Transposed view overlay (Tab): fields on the left, one column per selected row.
            Loader {
                id: transposedLoader

                anchors.fill: parent
                z: 20
                active: root.transposed
                visible: root.transposed

                sourceComponent: TransposedGrid {
                    results: root.results
                    edits: root.edits
                    startRow: root.transposedStartRow
                    endRow: root.transposedEndRow
                    rowHeight: root.rowHeight
                    onCloseRequested: actions.toggleTransposed()
                    onAnnounced: (text, assertive) => root.announce(text, assertive)
                }
            }
        }

        QuarryGridFooter {
            id: gridFooter

            grid: root
        }
    }

    // Made on the first right click.
    Loader {
        id: cellMenuLoader

        active: false

        sourceComponent: CellMenu {
            grid: root
        }
    }
}
