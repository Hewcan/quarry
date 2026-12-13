test('counts the rows of the tables, not the views', function () {
    mod.invoke('count-rows');
    assert.equal(mod.proposed.length, 1);
    var sql = mod.proposed[0];
    assert(sql.indexOf('FROM "main"."users"') !== -1);
    assert(sql.indexOf('FROM "main"."orders"') !== -1);
    assert(sql.indexOf('active_users') === -1, 'views are left out');
    assert.equal(sql.split('UNION ALL').length, 2);
    assert(sql.trim().slice(-1) === ';');
});

test('previews tables and views', function () {
    mod.invoke('preview-all');
    var lines = mod.proposed[0].trim().split('\n');
    assert.equal(lines.length, 3);
    assert.equal(lines[2], 'SELECT * FROM "main"."active_users" LIMIT 100;');
});

test('quotes awkward names', function () {
    mod.setSchema({ tables: [{ name: 'we"ird', kind: 'table', columns: [] }] });
    mod.invoke('preview-all');
    assert.equal(mod.proposed, ['SELECT * FROM "we""ird" LIMIT 100;\n']);
});

test('tells the user when there is nothing to work with', function () {
    mod.setSchema({ tables: [] });
    mod.invoke('count-rows');
    assert.equal(mod.proposed, []);
    assert.equal(mod.notifications.length, 1);
});
