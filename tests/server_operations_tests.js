/* Exercise the shipped receipt client without real timers or network mutations. */
const assert = require("node:assert/strict");
const fs = require("node:fs");
const vm = require("node:vm");
const source = fs.readFileSync("server/openwrt/luci-app-ocserv-easy/htdocs/luci-static/resources/ocserv-easy/operations.js", "utf8");
const apiSource = fs.readFileSync("server/openwrt/luci-app-ocserv-easy/htdocs/luci-static/resources/ocserv-easy/api.js", "utf8");
function transport(fetch) {
  const scope = { window: {}, AbortController, URLSearchParams, fetch, setTimeout, clearTimeout };
  vm.runInNewContext(apiSource, scope);
  return scope.window.OcservEasyAPI({ base: "/easy", token: "fixture", apiVersion: 10 });
}
function client(request, saved, storage, delays = []) {
  const values = saved || new Map();
  const context = { window: {}, Uint8Array, crypto: require("node:crypto").webcrypto,
    sessionStorage: storage || { getItem: k => values.get(k), setItem: (k, v) => values.set(k, v), removeItem: k => values.delete(k) },
    setTimeout: (fn, ms) => { delays.push(ms); queueMicrotask(fn); } };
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

  const json = (data, init) => new Response(JSON.stringify(data), init);
  let id503, submissions = 0, attempts = 0, api503;
  api503 = transport(async (path, settings) => {
    if (path.endsWith("/action")) {
      submissions++;
      const payload = JSON.parse(settings.body.get("payload"));
      assert.equal(payload.api_version, 10);
      id503 = payload.operation_id;
      return json({ ok: true, data: { id: id503, phase: "queued" } });
    }
    assert.equal(recovering.pending(), id503);
    if (attempts++ === 0) return new Response("<html>temporary outage</html>", { status: 503 });
    return json({ ok: true, data: { id: id503, phase: "succeeded", result: { effect: "service_changed" } } });
  });
  const recovering = client(api503.request);
  assert.equal((await recovering.mutate({ action: "service" })).effect, "service_changed");
  assert.equal(submissions, 1);
  const auth = transport(async () => new Response("<html>LuCI</html>", { status: 403, headers: { "X-LuCI-Login-Required": "yes" } }));
  const expired = client(auth.request, new Map([["ocserv-easy-operation:/easy", stale]]));
  await assert.rejects(expired.resume(), e => e.code === "session_expired");
  assert.equal(expired.pending(), stale);
  const malformed = transport(async () => new Response("<html>unexpected</html>"));
  await assert.rejects(malformed.request("status"), e => e.code === "invalid_response");
  const uncertain = client(malformed.request);
  await assert.rejects(uncertain.mutate({ action: "settings" }), e => e.code === "invalid_response");
  assert.match(uncertain.pending(), /^[a-f0-9]{32}$/);
  for (const [status, code] of [[400, "internal_error"], [502, "internal_error"], [400, "unknown_error"]]) {
    let posts = 0, receipt;
    const bridge = transport(async (path, settings) => {
      if (path.endsWith("/action")) {
        posts++;
        receipt = JSON.parse(settings.body.get("payload")).operation_id;
        return json({ok: false, error: code}, {status});
      }
      assert.equal(path, "/easy/operation?id=" + receipt);
      return json({ok: true, data: {id: receipt, phase: "succeeded", result: {effect: "done"}}});
    });
    const interrupted = client(bridge.request);
    await assert.rejects(interrupted.mutate({action: "service"}), e => e.code === code);
    assert.equal(interrupted.pending(), receipt);
    assert.equal((await interrupted.resume()).effect, "done");
    assert.equal(posts, 1);
  }
  for (const permanent of [true, false]) {
    const delays = [], code = permanent ? 'operation_state_invalid' : 'network_error';
    let writes = 0;
    const broken = client(async (_, payload) => {
      if (payload) { writes++; return {id: payload.operation_id, phase: 'running'}; }
      throw {code, uncertain: !permanent};
    }, null, null, delays);
    await assert.rejects(broken.mutate({action: 'settings'}), e => e.code === code);
    assert.equal(writes, 1);
    assert.deepEqual(delays, permanent ? [1500] : [1500, 3000, 6000, 10000]);
    assert.equal(!!broken.pending(), !permanent);
  }
  console.log(JSON.stringify({ passed: 18, boundary: "Actual v10 frontend fetch and receipt client; no network writes" }));
}
main().catch(error => { console.error(error); process.exitCode = 1; });
