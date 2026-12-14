const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');
const header = fs.readFileSync(path.join(__dirname, '../src/browser/BrowserContent.h'), 'utf8');
const script = header.match(/R"JS\(([\s\S]*)\)JS";/)[1];
function frame(src) {
    const properties = new Map();
    return {
        nodeType: 1, tagName: 'IFRAME', src,
        getAttribute() { return this.src; }, querySelectorAll() { return []; },
        style: {
            getPropertyValue(name) { return properties.get(name)?.[0] || ''; },
            getPropertyPriority(name) { return properties.get(name)?.[1] || ''; },
            setProperty(name, value, priority) { properties.set(name, [value, priority]); },
            removeProperty(name) { properties.delete(name); }
        }
    };
}
function run(host, frames = []) {
    const observers = [];
    const document = {documentElement: {nodeType: 1, tagName: 'HTML', querySelectorAll() { return frames; }}};
    vm.runInNewContext(script, {
        URL, document, location: {hostname: host, href: `https://${host}/`},
        MutationObserver: class {
            constructor(callback) { this.callback = callback; observers.push(this); }
            observe(target, options) { assert.equal(target, document); assert.equal(options.subtree, true); }
        }
    });
    return observers;
}
const promoUrl = 'https://ogs.google.com/widget/callout?prid=123';
for (const host of ['www.google.com', 'www.google.com.br', 'www.google.co.uk']) {
    const promo = frame(promoUrl);
    const normal = [frame('https://accounts.google.com/gsi/iframe'), frame('https://consent.google.com/'),
        frame('https://ogs.google.com/widget/account'), frame('https://ogs.google.com.evil.test/widget/callout'), frame('https://example.com/chrome')];
    const [observer] = run(host, [promo, ...normal]);
    assert.equal(promo.style.getPropertyValue('display'), 'none');
    assert.equal(promo.style.getPropertyPriority('display'), 'important');
    for (const item of normal) assert.equal(item.style.getPropertyValue('display'), '');
    const late = frame('about:blank');
    observer.callback([{type: 'childList', addedNodes: [late]}]);
    assert.equal(late.style.getPropertyValue('display'), '');
    late.src = 'https://ogs.google.com.br/widget/callout/sid?prid=456';
    observer.callback([{type: 'attributes', target: late}]);
    assert.equal(late.style.getPropertyValue('display'), 'none');
    late.style.setProperty('display', 'block', '');
    observer.callback([{type: 'attributes', target: late}]);
    assert.equal(late.style.getPropertyValue('display'), 'none');
    assert.equal(late.style.getPropertyPriority('display'), 'important');
    late.src = 'https://accounts.google.com/gsi/iframe';
    observer.callback([{type: 'attributes', target: late}]);
    assert.equal(late.style.getPropertyValue('display'), '');
    const nested = frame(promoUrl);
    observer.callback([{type: 'childList', addedNodes: [{nodeType: 3}, {nodeType: 1, tagName: 'DIV', querySelectorAll() { return [nested]; }}]}]);
    assert.equal(nested.style.getPropertyValue('display'), 'none');
}
for (const host of ['example.com', 'notgoogle.com', 'google.com.evil.test']) {
    const item = frame(promoUrl);
    assert.equal(run(host, [item]).length, 0);
    assert.equal(item.style.getPropertyValue('display'), '');
}
console.log('PASS: Chrome promotion filter; regional Google hosts; dynamic and reused frames; unrelated sites, login and consent preserved.');
