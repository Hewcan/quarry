pragma ComponentBehavior: Bound
import QtQuick
import Quarry.Controls

// The editing and keyboard logic of QuarryGrid: starting and ending a cell edit, inserting,
// duplicating and deleting rows, NULL, undo / redo, the record view and the key map. It holds no
// state of its own: everything lives in the grid (`grid`), which keeps the presentation.
QtObject {
    id: actions

    required property var grid

    // `typed` set: a printable key started the edit and replaces the content.
    function startEdit(typed) {
        const g = grid;
        if (!g.edits || g.rowCount === 0)
            return false;
        const reason = g.edits.blockReason(g.currentRow, g.currentColumn);
        if (reason !== "") {
            g.announce(reason, true);
            return false;
        }
        g.editRow = g.currentRow;
        g.editColumn = g.currentColumn;
        g.tableView.positionViewAtCell(Qt.point(g.currentColumn, g.currentRow), TableView.Contain);
        g.editing = true; // creates the editor
        g.edits.cellEditing = true;
        const field = g.editor as QTextField;
        field.text = typed !== undefined ? typed : g.edits.editText(g.editRow, g.editColumn);
        field.forceActiveFocus(Qt.OtherFocusReason);
        if (typed !== undefined)
            field.cursorPosition = field.length;
        else
            field.selectAll();
        g.announce(qsTr("Editing %1, row %2").arg(g.results.columnName(g.editColumn)).arg(g.editRow + 1), false);
        return true;
    }

    // Ends the edit; `commit` false drops the text. dRow / dColumn move the current cell after.
    function finishEdit(commit, dRow, dColumn, refocus) {
        const g = grid;
        if (!g.editing)
            return;
        const r = g.editRow;
        const c = g.editColumn;
        const text = (g.editor as QTextField).text;
        g.editing = false;
        g.edits.cellEditing = false;
        if (commit)
            g.edits.setCell(r, c, text);
        if (refocus !== false)
            g.body.forceActiveFocus(Qt.TabFocusReason);
        if (dRow !== 0 || dColumn !== 0)
            g.moveTo(r + dRow, c + dColumn, false);
        else if (commit)
            g.scheduleAnnounce();
    }

    function selectRow() {
        const g = grid;
        g.anchorRow = g.currentRow;
        g.anchorColumn = 0;
        g.setSelection(g.currentRow, 0, g.currentRow, g.results.columns - 1);
        g.scheduleAnnounce();
    }

    function copySelection(withHeader) {
        const g = grid;
        if (g.rowCount === 0 || g.results.columns === 0)
            return;
        const count = g.selectedCells.toLocaleString(Qt.locale(), "f", 0);
        if (g.selectedCells > g.results.maxCopyCells) {
            // Nothing is built or copied; the notice stays until the selection changes.
            g.notice = qsTr("Too many cells to copy (%1). Select fewer than %2 or use export.").arg(count).arg(g.results.maxCopyCells.toLocaleString(Qt.locale(), "f", 0));
            g.announce(g.notice, true);
            return;
        }
        (g.edits ?? g.results).copyToClipboard(g.selection.top, g.selection.left, g.selection.bottom, g.selection.right, withHeader);
        g.announce(qsTr("Copied %1 cells").arg(count), false);
    }

    function copyAs(format, top, left, bottom, right, header) {
        const g = grid;
        if (!g.queries || g.rowCount === 0 || g.results.columns === 0)
            return;
        const cells = (bottom - top + 1) * (right - left + 1);
        const count = cells.toLocaleString(Qt.locale(), "f", 0);
        if (!g.queries.copyAs(g.edits ?? g.results, g.queryTabId, format, top, left, bottom, right, header)) {
            g.notice = qsTr("Too many cells to copy (%1). Select fewer than %2 or use export.").arg(count).arg(g.results.maxCopyCells.toLocaleString(Qt.locale(), "f", 0));
            g.announce(g.notice, true);
            return;
        }
        g.announce(qsTr("Copied %1 cells").arg(count), false);
    }

    function resizeColumn(column, delta) {
        const g = grid;
        g.setWidth(column, g.widthOf(column) + delta);
        g.announce(qsTr("Column %1, width %2 characters").arg(g.results.columnName(column)).arg(Math.round(g.widthOf(column) / g.charWidth)), false);
    }

    function insertRow() {
        const g = grid;
        if (!g.edits)
            return;
        const r = g.edits.insertRow();
        if (r < 0) {
            g.announce(g.edits.blockReason(0, 0), true);
            return;
        }
        g.body.forceActiveFocus(Qt.TabFocusReason);
        g.moveTo(r, 0, false);
        g.announce(qsTr("New row added, row %1 of %2. Unset cells use DEFAULT.").arg(r + 1).arg(g.rowCount), false);
    }

    // A new row with the values of the current one (the primary key is left for the server).
    function duplicateRow() {
        const g = grid;
        if (!g.edits || g.rowCount === 0)
            return;
        const r = g.edits.duplicateRow(g.currentRow);
        if (r < 0) {
            g.announce(g.edits.blockReason(g.currentRow, 0) || qsTr("This row cannot be duplicated."), true);
            return;
        }
        g.body.forceActiveFocus(Qt.TabFocusReason);
        g.moveTo(r, 0, false);
        g.announce(qsTr("Row duplicated, new row %1 of %2.").arg(r + 1).arg(g.rowCount), false);
    }

    function deleteSelected() {
        const g = grid;
        if (!g.edits || g.rowCount === 0)
            return;
        const n = g.edits.deleteRows(g.selection.top, g.selection.bottom);
        if (n < 0)
            g.announce(g.edits.editable && !g.edits.reloading ? qsTr("Too many rows to delete at once. Select fewer than %1.").arg(g.edits.maxDeleteRows.toLocaleString(Qt.locale(), "f", 0)) : g.edits.blockReason(0, 0), true);
        else if (n === 0)
            g.announce(qsTr("The selected rows are already marked as deleted."), false);
        else
            g.announce(n === 1 ? qsTr("1 row marked as deleted. Save to apply.") : qsTr("%1 rows marked as deleted. Save to apply.").arg(n), false);
    }

    function setNull() {
        const g = grid;
        if (!g.edits || g.rowCount === 0)
            return;
        const reason = g.edits.nullBlockReason(g.currentRow, g.currentColumn);
        if (reason !== "") {
            g.announce(reason, true);
            return;
        }
        g.edits.setNull(g.currentRow, g.currentColumn);
        g.announce(qsTr("%1 set to NULL, row %2").arg(g.results.columnName(g.currentColumn)).arg(g.currentRow + 1), false);
    }

    function setDefault() {
        const g = grid;
        if (!g.edits || g.rowCount === 0)
            return;
        const reason = g.edits.defaultBlockReason(g.currentRow, g.currentColumn);
        if (reason !== "") {
            g.announce(reason, true);
            return;
        }
        g.edits.setDefault(g.currentRow, g.currentColumn);
        g.announce(qsTr("%1 set to DEFAULT, row %2").arg(g.results.columnName(g.currentColumn)).arg(g.currentRow + 1), false);
    }

    function clipboard() {
        const g = grid;
        const text = g.edits && g.queries ? g.queries.clipboardText() : "";
        if (g.edits && text === "")
            g.announce(qsTr("The clipboard has no text."), true);
        return text;
    }

    function pasted(result) {
        const g = grid;
        const cells = result.cells.toLocaleString(Qt.locale(), "f", 0);
        g.announce(result.skipped > 0 ? qsTr("Pasted %1 cells, %2 left out").arg(cells).arg(result.skipped) : qsTr("Pasted %1 cells").arg(cells), result.cells === 0);
    }

    // The clipboard from the first selected cell; one value alone fills the whole selection.
    function paste(emptyAsNull) {
        const g = grid;
        const text = clipboard();
        if (text === "")
            return;
        const s = g.selection;
        if (text.indexOf("\t") < 0 && text.indexOf("\n") < 0)
            pasted(g.edits.fill(s.top, s.left, s.bottom, s.right, text, emptyAsNull));
        else
            pasted(g.edits.paste(s.top, s.left, text, emptyAsNull));
    }

    function fillSelection() {
        const g = grid;
        const text = clipboard();
        const s = g.selection;
        if (text !== "")
            pasted(g.edits.fill(s.top, s.left, s.bottom, s.right, text, false));
    }

    function showEdited(text) {
        const g = grid;
        if (text === "") {
            g.announce(qsTr("Nothing to undo or redo"), false);
            return;
        }
        if (g.edits.lastRow >= 0) {
            g.currentRow = g.clamp(g.edits.lastRow, 0, g.rowCount - 1);
            g.anchorRow = g.currentRow;
            g.setSelection(g.currentRow, g.currentColumn, g.currentRow, g.currentColumn);
            g.tableView.positionViewAtRow(g.currentRow, TableView.Contain);
        }
        g.announce(text, false);
    }

    function undo() {
        if (grid.edits)
            showEdited(grid.edits.undo());
    }

    function redo() {
        if (grid.edits)
            showEdited(grid.edits.redo());
    }

    function toggleTransposed() {
        const g = grid;
        if (g.transposed) {
            g.transposed = false;
            g.body.forceActiveFocus(Qt.TabFocusReason);
            g.announce(qsTr("Table view"), false);
            return;
        }
        if (g.rowCount === 0 || g.results.columns === 0)
            return;
        g.transposedStartRow = g.clamp(g.selection.top, 0, g.rowCount - 1);
        g.transposedEndRow = g.clamp(g.selection.bottom, g.transposedStartRow, g.rowCount - 1);
        g.transposed = true;
        Qt.callLater(() => {
            if (g.transposedView)
                g.transposedView.focusTarget.forceActiveFocus(Qt.TabFocusReason);
        });
        const count = g.transposedEndRow - g.transposedStartRow + 1;
        g.announce(count === 1 ? qsTr("Record table, 1 row") : qsTr("Record table, %1 rows").arg(count), false);
    }

    function handleKey(event) {
        const g = grid;
        const shift = (event.modifiers & Qt.ShiftModifier) !== 0;
        const ctrl = (event.modifiers & Qt.ControlModifier) !== 0;
        const alt = (event.modifiers & Qt.AltModifier) !== 0;
        const meta = (event.modifiers & Qt.MetaModifier) !== 0;
        event.accepted = true;
        if (event.key === Qt.Key_Escape) {
            event.accepted = g.results.fetchingAll;
            if (event.accepted)
                g.results.cancelFetchAll();
            return;
        }
        if (g.rowCount === 0 || g.results.columns === 0) {
            event.accepted = false;
            return;
        }
        const r = g.currentRow;
        const c = g.currentColumn;
        switch (event.key) {
        case Qt.Key_Left:
            if (alt && shift)
                g.resizeColumn(c, -Theme.spacing * 4);
            else
                g.moveTo(r, c - 1, shift);
            break;
        case Qt.Key_Right:
            if (alt && shift)
                g.resizeColumn(c, Theme.spacing * 4);
            else
                g.moveTo(r, c + 1, shift);
            break;
        case Qt.Key_Up:
            g.moveTo(r - 1, c, shift);
            break;
        case Qt.Key_Down:
            g.moveTo(r + 1, c, shift);
            break;
        case Qt.Key_PageUp:
            g.moveTo(r - g.pageRows(), c, shift);
            break;
        case Qt.Key_PageDown:
            g.moveTo(r + g.pageRows(), c, shift);
            break;
        case Qt.Key_Home:
            g.moveTo(ctrl ? 0 : r, 0, shift);
            break;
        case Qt.Key_End:
            g.moveTo(ctrl ? g.rowCount - 1 : r, g.results.columns - 1, shift);
            break;
        case Qt.Key_Space:
            if (shift && !ctrl)
                g.selectRow();
            else if (ctrl && !shift)
                g.selectColumn(c);
            else
                event.accepted = false;
            break;
        case Qt.Key_F2:
        case Qt.Key_Return:
        case Qt.Key_Enter:
            if (g.edits && !ctrl && !alt)
                startEdit(undefined);
            else
                event.accepted = false;
            break;
        case Qt.Key_A:
            if (ctrl && !shift)
                g.selectAll();
            else
                event.accepted = false;
            break;
        case Qt.Key_V:
            if (ctrl && !shift && g.edits)
                paste(false);
            else
                event.accepted = false;
            break;
        case Qt.Key_Menu:
            g.openCellMenu(true);
            break;
        case Qt.Key_F10:
            if (shift)
                g.openCellMenu(true);
            else
                event.accepted = false;
            break;
        case Qt.Key_C:
            if (ctrl)
                g.copySelection(shift);
            else
                event.accepted = false;
            break;
        case Qt.Key_Tab:
            if (g.transposable && !shift && !ctrl && !alt && !meta)
                toggleTransposed();
            else
                event.accepted = false;
            break;
        default:
            event.accepted = false;
        }
        // A printable key starts editing and replaces the content.
        if (!event.accepted && g.edits && !ctrl && !alt && !meta && event.text.length === 1 && event.text >= " ") {
            event.accepted = true;
            startEdit(event.text);
        }
    }
}
