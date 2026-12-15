/* Drive the shipped scheduler for a minute at a time without wall-clock delays. */
const assert = require('node:assert/strict');
const fs = require('node:fs');
const vm = require('node:vm');
const source = fs.readFileSync('server/openwrt/luci-app-ocserv-easy/htdocs/luci-static/resources/ocserv-easy/polling.js', 'utf8');
let now = 0, pending, calls = 0, tab, state;
const scope = {
  window: {}, document: { hidden: false },
  setTimeout(callback, delay) {
    assert.equal(pending, undefined, 'only one poll timer may be live');
    assert.ok(Number.isFinite(delay) && delay >= 0);
    return pending = { callback, time: now + delay };
  },
  clearTimeout(timer) { if (timer === pending) pending = undefined; },
};
vm.runInNewContext(source, scope);
const schedule = scope.window.OcservEasyPolling(() => calls++, () => state, () => tab);
function advance(ms) {
  const end = now + ms, before = calls;
  while (pending && pending.time <= end) {
    assert.ok(calls - before < 30, 'unexpected polling loop');
    const { callback, time } = pending;
    pending = undefined;
    now = time;
    callback();
  }
  now = end;
  return calls - before;
}
schedule();
assert.equal(pending, undefined);
for (const [page, running, phase, expected] of [
  ['users', true, 'disabled', 12], ['settings', true, 'enabled', 5],
  ['users', false, 'disabled', 3], ['guard', false, 'disabled', 20],
  ...['queued', 'applying', 'pending', 'restoring'].map(p => ['export', false, p, 20]),
]) {
  tab = page;
  state = { running, guard: { phase } };
  schedule();
  assert.equal(advance(60000), expected, `${page}/${phase}`);
}
scope.document.hidden = true;
schedule(true);
assert.equal(advance(60000), 0);
scope.document.hidden = false;
schedule(true);
schedule(true);
assert.equal(advance(0), 1);
assert.equal(advance(3000), 1);
console.log('Polling: 60-second budgets, timer replacement and visibility passed');
