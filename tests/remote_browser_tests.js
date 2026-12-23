'use strict';
// Run with node tests/remote_browser_tests.js. No network or browser required.
const assert = require('node:assert/strict');
const vm = require('node:vm');
const fs = require('node:fs');
const elements = new Map();
function element() {
    return {
        dataset: {}, children: [],
        set textContent(value) { this.text = value; this.children = []; },
        get textContent() { return this.text; },
        appendChild(child) { this.children.push(child); },
        append() {}, insertBefore() {}, setAttribute() {}
    };
}
function get(id) {
    if (!elements.has(id)) elements.set(id, element());
    return elements.get(id);
}
const requests = [];
const context = vm.createContext({
    AbortController, setTimeout, clearTimeout, setInterval() {},
    document: { getElementById: get, querySelector: get, createElement: element },
    sessionStorage: { getItem() { return ''; } },
    Option: function (name) { this.value = name; },
    fetch: async (url, options) => {
        requests.push(options.body);
        return { status: 200, json: async () => ({
            ok: true, looks: ['A'], look: 'A', favorites: ['A'], profiles: [], contrastOn: true,
            saturationOn: false, saturation: 75
        }) };
    }
});
vm.runInContext('delete Array.prototype.at', context);
vm.runInContext(fs.readFileSync(require.resolve('../src/remote.js'), 'utf8'), context);
vm.runInContext("enqueue('status'); enqueue('set','contrast 5'); enqueue('set','contrast 8');", context);
setImmediate(() => {
    assert.deepEqual(requests, ['status\n', 'set\ncontrast 8']);
    assert.equal(get('notice').textContent, '');
    assert.equal(get('fav').children[0].textContent, 'A');
    assert.equal(get('look').value, 'A');
    assert.match(get('saturationOut').textContent, /^Off/);
    console.log('Remote controls passed');
});
