/* Exercise the shipped receipt client without real timers or network mutations. */
const assert = require("node:assert/strict");
const fs = require("node:fs");
const vm = require("node:vm");
const source = fs.readFileSync("server/openwrt/luci-app-ocserv-easy/htdocs/luci-static/resources/ocserv-easy/operations.js", "utf8");
function client(request, saved, storage) {
  const values = saved || new Map();
  const context = { window: {}, Uint8Array, crypto: require("node:crypto").webcrypto,
    sessionStorage: storage || { getItem: k => values.get(k), setItem: (k, v) => values.set(k, v), removeItem: k => values.delete(k) },
    setTimeout: fn => queueMicrotask(fn) };
  vm.runInNewContext(source, context);
  return context.window.OcservEasyOperations(request, { base: "/easy" });
}
async function main() {
  let calls = [], id, reads = 0;
  const jobs = client(async (path, payload) => {
    calls.push(path);
    if (payload) { id = payload.operation_id; return { id, phase: "queued" }; }
    assert.equal(path, "operation?id=" + id);
    if (reads++ === 0) throw { code: "request_timeout" };
    return { id, phase: "succeeded", result: { effect: "saved" } };
  });
  assert.equal((await jobs.mutate({ action: "settings" })).effect, "saved");
  assert.equal(calls.filter(p => p === "action").length, 1);
  assert.equal(jobs.pending(), null);

  const saved = new Map();
  const lost = client(async () => { throw { code: "action_timeout" }; }, saved);
  await assert.rejects(lost.mutate({ action: "service" }), e => e.code === "action_timeout");
  id = lost.pending(); assert.match(id, /^[a-f0-9]{32}$/);
  await assert.rejects(lost.mutate({ action: "service" }), e => e.code === "operation_pending");
  const resumed = client(async path => {
    assert.equal(path, "operation?id=" + id);
    return { id, phase: "succeeded", result: { effect: "service_changed" } };
  }, saved);
  assert.equal((await resumed.resume()).effect, "service_changed");
  assert.equal(saved.size, 0);

  const rejected = client(async () => { throw { code: "forbidden" }; });
  await assert.rejects(rejected.mutate({ action: "settings" }), e => e.code === "forbidden");
  assert.equal(rejected.pending(), null);
  const failed = client(async (path, payload) => payload ? { id: payload.operation_id, phase: "failed", error: "stale_revision" } : null);
  await assert.rejects(failed.mutate({ action: "settings" }), e => e.code === "stale_revision");
  assert.equal(failed.pending(), null);
  const immediate = client(async (path, payload) => {
    assert.equal(payload.background, undefined); return { effect: "saved" };
  });
  assert.equal((await immediate.mutate({ action: "save_user" })).effect, "saved");
  for (const readable of [true, false]) {
    let submissions = 0;
    const brokenStorage = client(async () => { submissions++; throw { code: "network_error" }; }, null, {
      getItem: () => { if (readable) return null; throw new Error("unavailable"); },
      setItem: () => { throw new Error("quota"); }, removeItem: () => { throw new Error("unavailable"); }
    });
    await assert.rejects(brokenStorage.mutate({ action: "settings" }));
    assert.match(brokenStorage.pending(), /^[a-f0-9]{32}$/);
    await assert.rejects(brokenStorage.mutate({ action: "service" }), e => e.code === "operation_pending");
    assert.equal(submissions, 1);
  }
  const stale = "a".repeat(32);
  const uncleared = client(async () => ({ id: stale, phase: "succeeded", result: { effect: "saved" } }), null, {
    getItem: () => stale, setItem: () => {}, removeItem: () => { throw new Error("unavailable"); }
  });
  await uncleared.resume();
  assert.equal(uncleared.pending(), null);
  console.log(JSON.stringify({ passed: 9, boundary: "Actual frontend operation client; deterministic timers and transport" }));
}
main().catch(error => { console.error(error); process.exitCode = 1; });
