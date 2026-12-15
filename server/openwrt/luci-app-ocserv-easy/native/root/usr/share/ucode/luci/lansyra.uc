/* SPDX-License-Identifier: GPL-3.0-or-later */
import { mkstemp, popen } from 'fs';

const group = 'luci-app-ocserv-easy';
const payloadLimit = 65536;
const replyLimit = 4194304;

function can_write(session, name) {
	return ubus.call('session', 'access', {
		ubus_rpc_session: session, scope: 'uci', object: name, 'function': 'write'
	})?.access == true;
}

function send_json(http, reply) {
	if (!reply.ok) {
		const status = reply.error == 'internal_error' ? 502 :
			reply.error == 'forbidden' ? 403 : reply.error == 'stale_revision' ? 409 : 400;
		http.status(status, 'Request failed');
	}
	http.prepare_content('application/json');
	print(sprintf('%J', reply));
}

function invoke(request) {
	const input = mkstemp('lansyra-rpc');
	if (!input)
		return null;
	const fd = input.fileno();
	const message = sprintf('%J', request);
	let answer = null;
	if (type(fd) == 'int' && fd >= 3 && length(message) <= payloadLimit * 6 + 4096 &&
	    input.write(message) == length(message) && input.flush()) {
		// The OpenWrt 25.12 fs.popen API takes a command string. The only
		// interpolation is a descriptor allocated by this LuCI process.
		const child = popen(sprintf('exec /usr/libexec/lansyra-backend rpc %d', fd), 'r');
		if (child) {
			const output = child.read(replyLimit + 2);
			if (child.close() == 0 && type(output) == 'string' && length(output) <= replyLimit + 1) {
				try {
					answer = json(output);
				}
				catch (_) { /* No request or response text in diagnostics. */ }
			}
		}
	}
	input.close();
	return answer;
}

/* Only menu.d routes through LuCI's authenticated dispatcher call this module.
 * post:true there keeps the existing token check. No public ubus object can
 * receive the transport identity or supply Guard's connection peer. */
function api(method) {
	// The dispatcher binds http, ctx and ubus as request scope via call().
	http.header('Cache-Control', 'no-store');
	http.header('X-Content-Type-Options', 'nosniff');
	const session = ctx?.authsession;
	const roles = ctx?.authacl?.['access-group']?.[group];
	if (!session || !roles || (!('read' in roles) && !('write' in roles)))
		return send_json(http, { ok: false, error: 'forbidden' });

	const write = ('write' in roles) && can_write(session, 'ocserv');
	const settings = write && can_write(session, 'firewall') && can_write(session, 'openclash') &&
		can_write(session, 'nikki') && can_write(session, 'momo');
	const guard = settings && can_write(session, 'dhcp');
	const request = { method, identity: { session, read: true, write, settings, guard, peer: http.getenv('REMOTE_ADDR') ?? '' } };
	if (method == 'action') {
		if (!write)
			return send_json(http, { ok: false, error: 'forbidden' });
		const raw = http.formvalue('payload');
		if (type(raw) != 'string' || !length(raw) || length(raw) > payloadLimit)
			return send_json(http, { ok: false, error: 'bad_request' });
		request.payload = raw;
	}
	else if (method == 'operation') {
		request.params = { id: http.formvalue('id') ?? '' };
	}
	else if (method == 'download') {
		request.params = { kind: http.formvalue('kind') ?? '', server: http.formvalue('server') ?? '', platform: http.formvalue('platform') ?? '' };
	}

	const reply = invoke(request);
	if (type(reply) != 'object' || type(reply.ok) != 'bool')
		return send_json(http, { ok: false, error: 'internal_error' });
	if (method == 'download' && reply.ok) {
		const data = reply.data;
		if (type(data?.content) != 'string' || (data?.filename != 'ca.pem' && data?.filename != 'Lansyra.vpn'))
			return send_json(http, { ok: false, error: 'internal_error' });
		http.header('Content-Disposition', sprintf('attachment; filename="%s"', data.filename));
		http.prepare_content('application/octet-stream');
		print(data.content);
	}
	else send_json(http, reply);
}

/* LuCI's function dispatcher uses require(), not a static module import. */
return { api };
