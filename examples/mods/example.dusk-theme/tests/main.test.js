function channel(hex, from) {
    var c = parseInt(hex.substr(from, 2), 16) / 255;
    return c <= 0.03928 ? c / 12.92 : Math.pow((c + 0.055) / 1.055, 2.4);
}
function luminance(hex) {
    return 0.2126 * channel(hex, 1) + 0.7152 * channel(hex, 3) + 0.0722 * channel(hex, 5);
}
function contrast(a, b) {
    var x = luminance(a), y = luminance(b);
    return (Math.max(x, y) + 0.05) / (Math.min(x, y) + 0.05);
}

test('registers one theme with valid colours', function () {
    var themes = mod.themes();
    assert.equal(themes.length, 1);
    assert.equal(themes[0].id, 'dusk');
    assert.equal(themes[0].name, 'Dusk');
    Object.keys(themes[0].tokens).forEach(function (name) {
        assert(/^#[0-9a-f]{6}$/i.test(themes[0].tokens[name]), name + ' is not #rrggbb');
    });
});

test('keeps the contrast Quarry demands', function () {
    var t = mod.themes()[0].tokens;
    assert(contrast(t.fgDefault, t.bgCanvas) >= 4.5, 'text on canvas');
    assert(contrast(t.fgOnAccent, t.accent) >= 4.5, 'text on accent');
    assert(contrast(t.fgMuted, t.bgCanvas) >= 4.5, 'muted text on canvas');
    assert(contrast(t.selectionFg, t.selectionBg) >= 4.5, 'selected text');
});
