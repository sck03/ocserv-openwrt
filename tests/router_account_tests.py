"""Opt-in account traffic acceptance against an already configured OpenWrt proxy.

Uses real OpenConnect clients in two isolated network namespaces. Restores VPN
settings, removes test accounts/devices/rules, and leaves the selected proxy on.
Never uploads firmware or modifies proxy nodes/subscriptions.
"""
import argparse
import ipaddress
import json
import os
from pathlib import Path
import secrets
import shlex
import sys
import time

import paramiko


class Router:
    def __init__(self, host, password):
        self.ssh = paramiko.SSHClient()
        self.ssh.load_system_host_keys()
        self.ssh.set_missing_host_key_policy(paramiko.AutoAddPolicy())
        self.ssh.connect(host, username='root', password=password, timeout=15,
                         look_for_keys=False, allow_agent=False)
        self.admin = self.ssh.get_transport().sock.getsockname()[0]

    def run(self, text, data=None, timeout=35, check=True):
        i, o, e = self.ssh.exec_command(text, timeout=timeout)
        if data is not None:
            i.write(data); i.flush()
        i.channel.shutdown_write()
        output = o.read().decode('utf8', 'replace')
        error = e.read().decode('utf8', 'replace')
        code = o.channel.recv_exit_status()
        if check and code:
            raise RuntimeError(f'Remote command {text[:200]!r} exited {code}: {(output + error)[-1800:]}')
        return code, output

    def lua(self, source, data=None, timeout=150):
        # Program and request use different channels: passwords never enter argv.
        source = 'local ok,err=pcall(function()\n' + source + '\nend);if not ok then print(require("luci.jsonc").stringify({error=type(err)=="table" and err.code or "lua_error"})) end'
        command = 'lua -e ' + shlex.quote(source)
        _, out = self.run(command, json.dumps(data) if data is not None else None, timeout)
        result = json.loads(out)
        if result.get('error'):
            raise RuntimeError(result['error'])
        return result

    def backend(self, request=None, operation='data'):
        return self.lua('''local j=require "luci.jsonc";local b=require "luci.model.ocserv_easy.backend"
local ok,res=pcall(function()
 OPERATION
end)
if not ok then res={error=type(res)=="table" and res.code or "internal_error"} end
print(j.stringify(res))'''.replace('OPERATION',
            'local r=j.parse(io.read("*a"));r.revision=b.data().revision;return b.action(r,' + json.dumps(self.admin) + ')' if request else
            'return b.' + operation + '(' + (json.dumps(self.admin) if operation == 'data' else '') + ')'), request)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--host', required=True)
    ap.add_argument('--proxy', choices=('openclash', 'nikki', 'momo', 'gateway'), required=True)
    ap.add_argument('--home-network', required=True)
    ap.add_argument('--gateway', required=True)
    ap.add_argument('--dns', required=True)
    ap.add_argument('--proxy-gateway', help='Routing-capable LAN gateway for generic mode')
    ap.add_argument('--proxy-dns', help='LAN DNS for generic mode')
    ap.add_argument('--exercise', action='store_true')
    ap.add_argument('--password-stdin', action='store_true')
    ap.add_argument('--guard', action='store_true', help='Also verify coexistence with physical LAN isolation')
    ap.add_argument('--output', type=Path, required=True)
    args = ap.parse_args()
    password = sys.stdin.readline().rstrip('\r\n') if args.password_stdin else os.environ.get('LANSYRA_ROUTER_PASSWORD')
    if not args.exercise or not password:
        ap.error('--exercise and router credentials are required')
    r = Router(args.host, password)
    baseline = r.backend()
    if baseline['running'] or baseline['settings'].get('account_policy') == '1' or baseline['guard']['phase'] != 'disabled':
        raise RuntimeError('Begin with VPN stopped, account policy off, physical LAN isolation off')
    if args.proxy == 'gateway':
        if not args.proxy_gateway or not args.proxy_dns or args.guard:
            ap.error('Gateway mode requires --proxy-gateway/--proxy-dns and does not support --guard')
        engine = {'name': 'gateway'}
    else:
        engine = r.lua('local p=require "luci.model.ocserv_easy.proxy";local c=require("uci").cursor();print(require("luci.jsonc").stringify({name=p.detect(c)}))')
    if engine['name'] != args.proxy:
        raise RuntimeError('Requested proxy must be the sole enabled and running service')
    token = secrets.token_hex(3)
    work = '/tmp/lansyra-account-' + token
    table = 'lansyra_test_' + token
    clients, users, checks, failures = {}, [], [], []
    changed = False

    def passed(label):
        checks.append(label)
        print('PASS ' + label, flush=True)

    def action(**request):
        # The guard worker can briefly own the configuration lease after a
        # firewall reload. Only this explicit pre-mutation rejection is safe
        # to retry; network/SSH timeouts must never replay a write.
        for attempt in range(50):
            try:
                return r.backend(request)
            except RuntimeError as error:
                if str(error) != 'busy' or attempt == 49:
                    raise
                time.sleep(.1)

    def stop_client(client):
        pid = client['base'] + '.pid'
        r.run('if [ -s ' + shlex.quote(pid) + ' ]; then p=$(cat ' + shlex.quote(pid) + '); '
              'case "$(readlink /proc/$p/exe)" in */openconnect) kill -INT "$p" 2>/dev/null || true;; esac; fi', check=False)

    def connect(client):
        stop_client(client)
        r.run('rm -f ' + shlex.quote(client['base'] + '.ip'))
        argv = ['ip', 'netns', 'exec', client['ns'], 'openconnect', '--non-inter', '--passwd-on-stdin',
                '--user=' + client['user'], '--servercert=' + pin, '--script=' + client['base'] + '.sh',
                '--interface=qa-vpn', '--background', '--pid-file=' + client['base'] + '.pid', '--no-proxy',
                'https://' + client['transport'] + ':' + settings['port']]
        code, _ = r.run(shlex.join(argv) + ' >' + shlex.quote(client['base'] + '.log') + ' 2>&1', client['password'] + '\n', timeout=45, check=False)
        if code:
            _, log = r.run('tail -20 ' + shlex.quote(client['base'] + '.log'))
            raise RuntimeError('OpenConnect failed: ' + log)
        for _ in range(25):
            _, raw = r.run('cat ' + shlex.quote(client['base'] + '.ip') + ' 2>/dev/null', check=False)
            if raw.strip():
                client['ip'] = raw.strip()
                return
            time.sleep(.2)
        raise RuntimeError('VPN tunnel did not become ready for ' + client['mode'])

    def in_client(client, argv, check=True):
        return r.run(shlex.join(['ip', 'netns', 'exec', client['ns']] + argv), check=check)

    def lan(client):
        _, code = in_client(client, ['curl', '-sS', '-o', '/dev/null', '-w', '%{http_code}',
            '--connect-timeout', '5', '--max-time', '8', 'http://' + args.gateway + '/'])
        assert code.strip() != '000'

    def https(client):
        # Resolve explicitly; never accidentally use the namespace host resolver.
        _, answer = in_client(client, ['nslookup', 'example.com', args.dns if client['mode'] == 'direct' else args.proxy_dns if args.proxy == 'gateway' else '10.78.0.1'])
        assert 'Name:' in answer or 'name =' in answer, answer
        _, code = in_client(client, ['curl', '-sS', '-o', '/dev/null', '-w', '%{http_code}',
            '--connect-timeout', '8', '--max-time', '15', 'https://example.com/'])
        assert code.strip() == '200', code

    def counters():
        _, text = r.run('nft -j list table inet ' + table)
        result = {}
        for item in json.loads(text)['nftables']:
            rule = item.get('rule', {})
            if 'comment' in rule:
                result[rule['comment']] = sum(e.get('counter', {}).get('packets', 0) for e in rule['expr'])
        return result

    def guard_phase(wanted):
        for _ in range(90):
            state = r.backend()['guard']
            if state['phase'] in wanted:
                return state
            if state['phase'] == 'recovery_failed':
                raise RuntimeError('Physical LAN isolation recovery failed')
            time.sleep(.5)
        raise RuntimeError('Physical LAN isolation did not reach ' + ','.join(wanted))

    def proxy_ready():
        if args.proxy == 'gateway': return
        for _ in range(90):
            value = r.lua('print(require("luci.jsonc").stringify({ready=require("luci.model.ocserv_easy.proxy").ready(' + json.dumps(args.proxy) + ',true)}))')
            if value.get('ready'):
                return
            time.sleep(.5)
        raise RuntimeError('Proxy rules/listeners did not recover after firewall reload')

    try:
        r.run('command -v openconnect >/dev/null; test ! -e ' + work + '; mkdir -m 700 ' + work)
        _, route = r.run('ip -4 route show 192.0.2.240/29')
        if route.strip():
            raise RuntimeError('Reserved test transport subnet is already used')
        settings = dict(baseline['settings'], account_policy='1', home_network=args.home_network,
                        direct_gateway=args.gateway, direct_dns=args.dns, ipaddr='10.77.0.0', netmask='255.255.255.0',
                        proxy_ipaddr='10.78.0.0', proxy_netmask='255.255.255.0', ip6addr='', route_mode='all', routes=[], dns=['10.78.0.1'])
        if args.proxy == 'gateway':
            settings.update(proxy_mode='gateway', proxy_gateway=args.proxy_gateway, proxy_dns=args.proxy_dns)
        else:
            settings['proxy_mode'] = 'auto'
        changed = True
        action(action='settings', settings=settings, allow_restart=True)
        passed('account policy committed with generic gateway routes' if args.proxy == 'gateway' else 'account policy committed with real proxy ACL, ingress and DNS listeners')
        action(action='service', command='start')
        pin = r.lua('local b=require "luci.model.ocserv_easy.backend";local p=b.export("pin",' + json.dumps('https://' + args.host + ':' + settings['port']) + ',"windows");print(require("luci.jsonc").stringify({pin=p:match("ServerPin=([^%s]+)")}))')['pin']
        tcp_ports = [9]
        if args.proxy != 'gateway':
            diag = r.lua('print(require("luci.jsonc").stringify(require("luci.model.ocserv_easy.proxy").diagnostics(require("uci").cursor(),' + json.dumps(args.proxy) + ')))')
            tcp_ports = [p['port'] for p in diag['targets'].get('lan_redirect', {}).get('ports', [])]
            if args.proxy == 'openclash':
                tcp_ports = [int(r.run('uci -q get openclash.config.proxy_port')[1].strip())]
            assert tcp_ports
        audit = f'''table inet {table} {{
chain observe_input {{ type filter hook input priority -5; policy accept;
 ip saddr 10.78.0.0/24 tcp dport {{ {', '.join(map(str,tcp_ports))} }} counter comment "proxy_tcp"
 ip saddr 10.77.0.0/24 tcp dport {{ {', '.join(map(str,tcp_ports))} }} counter comment "direct_proxy"
}}
chain observe_forward {{ type filter hook forward priority -5; policy accept;
 ip saddr 10.77.0.0/24 oifname "br-lan" counter comment "direct_forward"
 ip saddr 10.78.0.0/24 oifname "br-lan" counter comment "proxy_forward"
}}
chain observe_dns {{ type filter hook prerouting priority -89; policy accept;
 ip saddr 10.77.0.0/24 ip daddr {args.dns} meta l4proto {{tcp,udp}} th dport 53 counter comment "direct_dns"
 ip saddr 10.78.0.0/24 meta l4proto udp meta mark != 0 counter comment "proxy_udp"
}}
}}'''
        r.run('nft -f -', audit)
        with r.ssh.open_sftp() as sftp:
            for index, mode in enumerate(('direct', 'proxy')):
                client = dict(mode=mode, ns='la' + token + mode[0], host_if='la' + token + mode[0] + 'h',
                    peer='la' + token + mode[0] + 'p', base=work + '/' + mode,
                    user='lansyra_qa_' + token + '_' + mode, password=secrets.token_urlsafe(24),
                    transport='192.0.2.' + str(index * 4 + 241))
                clients[mode] = client
                action(action='save_user', name=client['user'], group='*', password=client['password'], enabled=True, access=mode)
                row = next(u for u in r.backend()['users'] if u['name'] == client['user'])
                users.append(client['user']); client['id'] = row['id']
                script = '''#!/bin/sh
set -eu
case "$reason" in connect|reconnect)
 ip link set "$TUNDEV" up
 ip addr replace "$INTERNAL_IP4_ADDRESS/32" dev "$TUNDEV"
 ip route replace default dev "$TUNDEV"
 printf '%s' "$INTERNAL_IP4_ADDRESS" > BASE.ip
;; esac
'''.replace('BASE', client['base'])
                with sftp.file(client['base'] + '.sh', 'w') as f:
                    f.write(script)
                sftp.chmod(client['base'] + '.sh', 0o700)
                r.run(shlex.join(['ip', 'netns', 'add', client['ns']]))
                for argv in [
                    ['ip', 'link', 'add', client['host_if'], 'type', 'veth', 'peer', 'name', client['peer']],
                    ['ip', 'link', 'set', client['peer'], 'netns', client['ns']],
                    ['ip', 'addr', 'add', client['transport'] + '/30', 'dev', client['host_if']],
                    ['ip', 'link', 'set', client['host_if'], 'up'],
                    ['ip', '-n', client['ns'], 'link', 'set', 'lo', 'up'],
                    ['ip', '-n', client['ns'], 'addr', 'add', '192.0.2.' + str(index * 4 + 242) + '/30', 'dev', client['peer']],
                    ['ip', '-n', client['ns'], 'link', 'set', client['peer'], 'up']]:
                    r.run(shlex.join(argv))
                r.run('mkdir -p /etc/netns/' + client['ns'])
                with sftp.file('/etc/netns/' + client['ns'] + '/resolv.conf', 'w') as f:
                    f.write('nameserver ' + (args.dns if mode == 'direct' else args.proxy_dns if args.proxy == 'gateway' else '10.78.0.1') + '\n')
                r.run('nft insert rule inet fw4 input iifname "' + client['host_if'] + '" accept comment "' + table + '"')
                connect(client)
                assert ipaddress.ip_address(client['ip']) in ipaddress.ip_network('10.77.0.0/24' if mode == 'direct' else '10.78.0.0/24')
                lan(client); https(client)
                passed(mode + ' account authenticates, uses its pool, reaches home LAN, resolves DNS and loads HTTPS')
        stats = counters()
        if args.proxy == 'gateway':
            # Query forwarded traffic using the actual ocserv-assigned interface.
            _, tunnel = r.run('ip -j -4 route get ' + clients['proxy']['ip'])
            device = json.loads(tunnel)[0]['dev']
            _, route = r.run(shlex.join(['ip', '-j', '-4', 'route', 'get', '1.1.1.1', 'from', clients['proxy']['ip'], 'iif', device]))
            assert json.loads(route)[0]['gateway'] == args.proxy_gateway, route
            assert stats['proxy_forward'] > 0 and stats['direct_forward'] > 0 and stats['direct_dns'] > 0
        else:
            assert stats['proxy_tcp'] > 0 and stats['direct_forward'] > 0 and stats['direct_dns'] > 0 and stats['direct_proxy'] == 0, stats
        passed('kernel counters and source route prove generic gateway egress' if args.proxy == 'gateway' else 'kernel counters prove authorized TCP reaches proxy, direct traffic uses LAN gateway and designated DNS')
        c = clients['direct']
        code, _ = in_client(c, ['curl', '-sS', '--max-time', '3', '--proxy', f'http://{args.host}:7890', 'http://example.com/'], check=False)
        assert code != 0
        passed('direct account cannot use a local explicit proxy listener')
        r.run('/etc/init.d/firewall reload', timeout=35)
        proxy_ready()
        for c in clients.values():
            # fw4 reload intentionally recreates its table; re-add test-only
            # transport ingress before opening a fresh TCP session later.
            r.run('nft insert rule inet fw4 input iifname "' + c['host_if'] + '" accept comment "' + table + '"')
            lan(c); https(c)
        passed('both live account bindings survive firewall reload with their own permissions')
        if args.guard:
            for c in clients.values():
                stop_client(c)
            action(action='guard', command='enable')
            state = guard_phase({'pending', 'enabled'})
            if state['phase'] == 'pending':
                action(action='guard', command='confirm', token=state['token'])
            guard_phase({'enabled'})
            for c in clients.values():
                r.run('nft insert rule inet fw4 input iifname "' + c['host_if'] + '" accept comment "' + table + '"')
                connect(c); lan(c); https(c)
            passed('physical LAN isolation coexists with both account pools and their DNS/egress policies')
            for c in clients.values():
                stop_client(c)
            action(action='guard', command='disable')
            guard_phase({'disabled'})
            for c in clients.values():
                r.run('nft insert rule inet fw4 input iifname "' + c['host_if'] + '" accept comment "' + table + '"')
                connect(c)
            passed('disabling physical LAN isolation retains account authorization')
        c = clients['proxy']
        action(action='save_user', id=c['id'], name=c['user'], group='*', password='', enabled=True, access='direct')
        for _ in range(20):
            online = r.backend(operation='status')['online'] or []
            if not any(u['name'] == c['user'] for u in online):
                break
            time.sleep(.2)
        assert not any(u['name'] == c['user'] for u in online)
        passed('changing a live account permission terminates its old session')
        c['mode'] = 'direct'
        connect(c)
        assert ipaddress.ip_address(c['ip']) in ipaddress.ip_network('10.77.0.0/24')
        lan(c)
        passed('revoked proxy account reconnects only in direct pool')
        if args.proxy != 'gateway': r.run('/etc/init.d/' + args.proxy + ' stop', timeout=100)
        https(clients['direct']); lan(clients['direct'])
        passed('direct account retains home and internet access after revocation' if args.proxy == 'gateway' else 'direct account retains home and internet access while proxy is stopped')
    except Exception as exc:
        failures.append(type(exc).__name__ + ': ' + str(exc))
        print('FAIL ' + failures[-1], flush=True)
    finally:
        for c in clients.values():
            stop_client(c)
        try:
            if r.backend()['guard']['phase'] != 'disabled':
                action(action='guard', command='disable')
                guard_phase({'disabled'})
            if changed:
                action(action='service', command='stop', allow_restart=True)
            for name in users:
                # UCI anonymous section IDs change when an earlier row is deleted.
                row = next((u for u in r.backend()['users'] if u['name'] == name), None)
                if row:
                    action(action='delete_user', id=row['id'])
            if changed:
                action(action='settings', settings=baseline['settings'], allow_restart=True)
            for c in clients.values():
                r.run('ip link del ' + c['host_if'], check=False)
                r.run('ip netns delete ' + c['ns'], check=False)
                r.run('rm -f /etc/netns/' + c['ns'] + '/resolv.conf; rmdir /etc/netns/' + c['ns'], check=False)
            r.run('nft delete table inet ' + table, check=False)
            # Restore reload removes owned transport rules after clients have stopped.
            r.run('/etc/init.d/firewall reload', timeout=35)
            if args.proxy != 'gateway': r.run('/etc/init.d/' + args.proxy + ' restart', timeout=100)
            r.run('rm -rf -- ' + shlex.quote(work))
            passed('test accounts, namespaces and audit rules removed; VPN settings restored')
        except Exception as exc:
            failures.append('Cleanup: ' + str(exc))
            print('FAIL ' + failures[-1], flush=True)
        r.ssh.close()
        args.output.parent.mkdir(parents=True, exist_ok=True)
        args.output.write_text(json.dumps(dict(proxy=args.proxy, checks=checks, failures=failures,
            boundary='Real N1 proxy and encrypted VPN packets; clients run in router network namespaces, not external WAN or phones.'), ensure_ascii=False, indent=2) + '\n', encoding='utf8')
    if failures:
        raise SystemExit(1)


if __name__ == '__main__':
    main()
