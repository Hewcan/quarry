// Copies the structure of the loaded tables as Markdown (names, types, keys; never rows).
// Shows: a command, quarry.schema(), quarry.copyText() and quarry.notify().

function cell(text) {
    return String(text).replace(/\|/g, '\\|');
}

function describe(table) {
    var name = table.schema ? table.schema + '.' + table.name : table.name;
    var lines = ['## ' + cell(name) + ' (' + table.kind + ')', ''];
    lines.push('| Column | Type | Key | Nullable |');
    lines.push('|---|---|---|---|');
    (table.columns || []).forEach(function (column) {
        lines.push('| ' + cell(column.name) + ' | ' + cell(column.type || '') + ' | '
                   + (column.primaryKey ? 'PK' : '') + ' | ' + (column.nullable ? 'yes' : 'no') + ' |');
    });
    return lines.join('\n');
}

quarry.registerCommand('copy', 'Copy structure as Markdown', function () {
    var schema = quarry.schema();
    var tables = (schema && schema.tables) || [];
    if (tables.length === 0) {
        quarry.notify('No tables are loaded yet. Open a connection and expand its tables first.');
        return;
    }
    quarry.copyText('# Database structure\n\n' + tables.map(describe).join('\n\n') + '\n');
    quarry.notify('Copied the structure of ' + tables.length + ' table(s) as Markdown.');
});
