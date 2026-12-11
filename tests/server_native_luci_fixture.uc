/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Mirror LuCI dispatcher.uc's "function" action, including dynamic loading. */
const mod = require('luci.lansyra');
assert(type(mod.api) == 'function');

const sid = '0123456789abcdef0123456789abcdef';
const peer = '192.0.2.20';
let source = peer;
let status, headers, payload, denied = null;
const env = {
	ctx: {},
	ubus: { call: (object, method, args) => {
		assert(object == 'session' && method == 'access' && args.ubus_rpc_session == sid && args['function'] == 'write');
		return { access: args.object != denied };
	} },
	http: {
		header: (name, value) => { headers[name] = value; },
		prepare_content: (kind) => { headers['Content-Type'] = kind; },
		status: (number) => { status = number; },
		getenv: (name) => { assert(name == 'REMOTE_ADDR'); return source; },
		formvalue: (key) => key == 'payload' ? payload : null
	}
};
function call_api(method) {
	status = 200; headers = {};
	let reply = render(() => call(mod.api, mod, env, method));
	assert(headers['Cache-Control'] == 'no-store' && headers['X-Content-Type-Options'] == 'nosniff');
	return reply;
}
assert(json(call_api('data')).error == 'forbidden' && status == 403);
env.ctx = { authsession: sid, authacl: { 'access-group': {} } };
assert(json(call_api('data')).error == 'forbidden' && status == 403);
env.ctx = { authsession: sid, authacl: { 'access-group': { 'luci-app-ocserv-easy': ['read'] } } };
let data = json(call_api('data')).data;
assert(data?.method == 'data' && !data.write && !data.peer);
payload = '{"api_version":10,"action":"guard","peer":"192.0.2.88","command":"confirm"}';
assert(json(call_api('action')).error == 'forbidden' && status == 403);
env.ctx.authacl['access-group']['luci-app-ocserv-easy'] = ['read', 'write'];
assert(json(call_api('data')).data?.peer == peer && status == 200);
assert(json(call_api('action')).data?.method == 'action' && status == 200);
denied = 'dhcp';
assert(json(call_api('action')).error == 'forbidden' && status == 403);
denied = null;
source = null;
assert(json(call_api('action')).error == 'guard_admin_not_lan' && status == 400);
source = peer;
assert(call_api('download') == 'fixture profile\n');
assert(headers['Content-Type'] == 'application/octet-stream' && headers['Content-Disposition'] == 'attachment; filename="Lansyra.vpn"');
print('Native LuCI adapter and C descriptor transport passed\n');
