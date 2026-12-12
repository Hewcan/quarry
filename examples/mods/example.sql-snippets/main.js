// Proposes queries built from the loaded schema. Shows: quarry.schema() and quarry.propose().
// propose() only puts text in the editor for you to read: nothing here can run a query.

function quote(name) {
    return '"' + String(name).replace(/"/g, '""') + '"';
}

function qualified(table) {
    return (table.schema ? quote(table.schema) + '.' : '') + quote(table.name);
}

function tablesOf(kinds) {
    var schema = quarry.schema();
    return ((schema && schema.tables) || []).filter(function (t) { return kinds.indexOf(t.kind) !== -1; });
}

function propose(tables, build, empty) {
    if (tables.length === 0) {
        quarry.notify(empty);
        return;
    }
    quarry.propose(build(tables));
}

quarry.registerCommand('count-rows', 'Count the rows of every table', function () {
    propose(tablesOf(['table']), function (tables) {
        return tables.map(function (t) {
            return "SELECT '" + t.name.replace(/'/g, "''") + "' AS \"table\", COUNT(*) AS \"rows\" FROM " + qualified(t);
        }).join('\nUNION ALL\n') + ';\n';
    }, 'No tables are loaded yet. Open a connection and expand its tables first.');
});

quarry.registerCommand('preview-all', 'Preview the first rows of every table', function () {
    propose(tablesOf(['table', 'view']), function (tables) {
        return tables.map(function (t) {
            return 'SELECT * FROM ' + qualified(t) + ' LIMIT 100;';
        }).join('\n') + '\n';
    }, 'No tables are loaded yet. Open a connection and expand its tables first.');
});
