test('copies the sample schema as Markdown', function () {
    mod.invoke('copy');
    assert.equal(mod.copied.length, 1);
    var lines = mod.copied[0].split('\n');
    assert.equal(lines[0], '# Database structure');
    assert.equal(lines[2], '## main.users (table)');
    assert.equal(lines[4], '| Column | Type | Key | Nullable |');
    assert.equal(lines[6], '| id | INTEGER | PK | no |');
    assert.equal(lines[8], '| email | TEXT |  | yes |');
    assert(mod.copied[0].indexOf('## main.active_users (view)') !== -1, 'views are listed');
    assert.equal(mod.notifications, ['Copied the structure of 3 table(s) as Markdown.']);
});

test('escapes pipes and works without a schema name', function () {
    mod.setSchema({ tables: [{ name: 'a|b', kind: 'table', columns: [{ name: 'x|y', type: 'TEXT', nullable: true }] }] });
    mod.invoke('copy');
    assert(mod.copied[0].indexOf('## a\\|b (table)') !== -1);
    assert(mod.copied[0].indexOf('| x\\|y | TEXT |  | yes |') !== -1);
});

test('says so when no tables are loaded and copies nothing', function () {
    mod.setSchema({ tables: [] });
    mod.invoke('copy');
    assert.equal(mod.copied, []);
    assert.equal(mod.notifications.length, 1);
    mod.setSchema(null);
    mod.invoke('copy');
    assert.equal(mod.copied, []);
});
