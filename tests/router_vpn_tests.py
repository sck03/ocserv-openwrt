"""Opt-in real VPN traffic test in an isolated OpenWrt network namespace."""
import argparse
import configparser
import ipaddress
import json
import os
from pathlib import Path
import re
import secrets
import shlex
import time

import paramiko
from router_api_tests import API_VERSION, RouterAPI

TRANSPORT = ipaddress.IPv4Network('192.0.2.240/30')
TRANSPORT_CHAIN_NAMES = ('input', 'mangle_prerouting', 'dstnat', 'mangle_output', 'nat_output')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--host', required=True)
    parser.add_argument('--openconnect', default='openconnect', help='Client command or absolute path on the router')
    parser.add_argument('--username', default='root')
    parser.add_argument('--known-hosts', type=Path)
    parser.add_argument('--exercise', action='store_true')
    parser.add_argument('--guard-enabled', action='store_true', help='Test an already confirmed VPN-only isolation session')
    parser.add_argument('--openclash', action='store_true', help='Use a temporary proxy account and verify actual OpenClash redirect traffic')
    parser.add_argument('--gateway-probe', choices=('icmp', 'dns'), default='icmp',
                        help='Use the authorized tunnel DNS path if site policy blocks ICMP to the LAN gateway')
    parser.add_argument('--cycles', type=int, default=0, help='Additional TLS connect/disconnect cycles (0-64)')
    parser.add_argument('--output', type=Path, default=Path('test-results/router-vpn.json'))
    args = parser.parse_args()
    password = os.environ.get('LANSYRA_ROUTER_PASSWORD')
    if not args.exercise or password is None:
        parser.error('--exercise and LANSYRA_ROUTER_PASSWORD are required; use a disposable LAN router')
    if not 0 <= args.cycles <= 64:
        parser.error('--cycles must be between 0 and 64')
    ssh = paramiko.SSHClient()
    ssh.load_system_host_keys()
    if args.known_hosts:
        ssh.load_host_keys(str(args.known_hosts))
    ssh.connect(args.host, username=args.username, password=password, look_for_keys=False, allow_agent=False, timeout=12)
    api = RouterAPI('http://' + args.host, args.username, password)
    original = api.data()
    assert original['api_version'] == API_VERSION
    expected_guard = 'enabled' if args.guard_enabled else 'disabled'
    if not original['running'] or original['guard']['phase'] != expected_guard or original['recovery_pending']:
        raise RuntimeError('VPN must be running with no recovery pending and isolation must be ' + expected_guard)
    token = secrets.token_hex(3)
    ns, host_if, peer_if = 'lansyra-qa-' + token, 'lq' + token + 'h', 'lq' + token + 'p'
    account, secret = 'lansyra_vpn_' + token, secrets.token_urlsafe(24)
    assert not any(row['name'] == account for row in original['users'])
    marker = 'lansyra-qa-' + token
    work, account_attempted, created_ns, dns_directory = None, False, False, False
    audit_table, audit_created = 'lansyra_qa_' + token, False
    settings = original['settings']
    port = int(settings['port'])
    assert 1 <= port <= 65535
    # The management address can also be the VPN's DNS address. Use the
    # actual namespace listener for the pin profile, avoiding that overlap.
    endpoint = f'https://{TRANSPORT[1]}:{port}'
    policy = settings['account_policy'] == '1'
    access = 'proxy' if args.openclash else 'direct'
    account_pool = ipaddress.IPv4Network((settings['proxy_ipaddr'], settings['proxy_netmask']) if args.openclash
                                        else (settings['ipaddr'], settings['netmask']))
    gateway = str(ipaddress.IPv4Address(settings['direct_gateway']) if policy else account_pool.network_address + 1)
    dns = str(ipaddress.ip_address(settings['direct_dns'] if policy and access == 'direct' else settings['dns'][0]))
    if args.openclash:
        if not policy or settings['proxy_mode'] == 'gateway':
            raise RuntimeError('OpenClash test requires current per-account proxy policy')
        proxy = api.api('proxy-status')
        redirect_ports = sorted({int(row['port']) for row in proxy.get('targets', {}).get('openclash', {}).get('ports', [])
                                 if row.get('tcp') and 0 < int(row['port']) <= 65535})
        if proxy.get('proxy') != 'openclash' or not proxy.get('running') or not redirect_ports:
            raise RuntimeError('An active OpenClash TCP redirect is required; no proxy settings were changed')
    checks, errors = [], []
    resources = []

    def command(text, input_text=None, timeout=35, check=True):
        stdin, stdout, stderr = ssh.exec_command(text, timeout=timeout)
        if input_text is not None:
            stdin.write(input_text)
            stdin.flush()
        stdin.channel.shutdown_write()
        output = stdout.read().decode('utf-8', 'replace') + stderr.read().decode('utf-8', 'replace')
        status = stdout.channel.recv_exit_status()
        if check and status:
            raise RuntimeError('Remote command failed (' + str(status) + '): ' + output[-1600:])
        return status, output

    def passed(label):
        checks.append(label)
        print('PASS ' + label, flush=True)

    def sample_resources():
        _, output = command('''set -e
pid=$(cat /var/run/ocserv.pid)
case "$pid" in ''|*[!0-9]*) exit 1;; esac
[ "$(readlink "/proc/$pid/exe")" = /usr/sbin/ocserv ]
printf '%s ' "$(find "/proc/$pid/fd" -mindepth 1 -maxdepth 1 | wc -l)"
awk '/^VmRSS:/ {print $2}' "/proc/$pid/status"
''')
        fds, rss = map(int, output.split())
        resources.append({'fds': fds, 'rss_kib': rss})

    def online(*, await_connection=False):
        result = api.api('online')
        if result['online_error']:
            if await_connection:
                return []
            raise RuntimeError('Cannot verify session state: occtl online query failed')
        return [row for row in result['online'] or [] if row['name'] == account]

    def stop_client():
        if work:
            pidfile = shlex.quote(work + '/client.pid')
            command(f'''if [ -s {pidfile} ]; then
    read -r pid < {pidfile}
    case "$pid" in ''|*[!0-9]*) exit 1;; esac
    running() {{
        case "$(readlink "/proc/$pid/exe")" in */openconnect) ;; *) return 1;; esac
        ip netns pids {shlex.quote(ns)} | grep -Fxq "$pid"
    }}
    if running; then
        kill -INT "$pid" 2>/dev/null || true
        for _ in 1 2 3 4 5; do
            running || exit 0
            sleep 1
        done
        ! running
    fi
fi''')

    def add_transport_rules():
        # Keep the synthetic outer TCP/UDP socket out of router-local proxy
        # interception. Inner traffic on vpns* still uses real site policy.
        hosts = f'ip saddr {TRANSPORT[2]} ip daddr {TRANSPORT[1]} '
        inbound = f'iifname "{host_if}" {hosts}meta l4proto {{ tcp, udp }} th dport {port}'
        hosts = f'ip saddr {TRANSPORT[1]} ip daddr {TRANSPORT[2]} '
        outbound = f'oifname "{host_if}" {hosts}meta l4proto {{ tcp, udp }} th sport {port}'
        _, listing = command('nft -j list table inet fw4')
        chains = {item['chain']['name'] for item in json.loads(listing)['nftables'] if 'chain' in item}
        assert 'input' in chains
        rules = []
        for chain in TRANSPORT_CHAIN_NAMES:
            if chain in chains:
                match = outbound if chain in ('mangle_output', 'nat_output') else inbound
                verdict = 'accept' if chain == 'input' else 'return'
                rules.append(f'insert rule inet fw4 {chain} {match} {verdict} comment "{marker}"')
        command('nft -f -', '\n'.join(rules) + '\n')

    def connect(dtls):
        stop_client()
        command('rm -f ' + shlex.quote(work + '/ready') + ' ' + shlex.quote(work + '/client.pid'))
        argv = ['ip', 'netns', 'exec', ns, args.openconnect, '--protocol=anyconnect', '--non-inter',
                '--passwd-on-stdin', '--user=' + account, '--servercert=' + pin,
                '--script=' + work + '/vpnc.sh', '--interface=lansyra-qa', '--background',
                '--pid-file=' + work + '/client.pid', '--no-proxy']
        if not dtls:
            argv.append('--no-dtls')
        argv.append(endpoint)
        status, _ = command(shlex.join(argv) + ' >' + shlex.quote(work + '/client.log') + ' 2>&1',
                            secret + '\n', timeout=40, check=False)
        if status:
            _, log = command('tail -n 20 ' + shlex.quote(work + '/client.log'))
            raise RuntimeError(f'OpenConnect startup failed ({status}): ' + log.replace(secret, '[redacted]'))
        for _ in range(40):
            ready, address = command('cat ' + shlex.quote(work + '/ready'), check=False)
            if ready == 0 and address.strip() and online(await_connection=True):
                assigned = ipaddress.IPv4Address(address.strip())
                assert assigned in account_pool, 'Tunnel address is outside the account pool'
                return assigned
            time.sleep(0.2)
        _, log = command('tail -n 20 ' + shlex.quote(work + '/client.log'))
        raise RuntimeError('No visible VPN session: ' + log.replace(secret, '[redacted]'))

    def wait_dtls():
        deadline = time.monotonic() + 75  # Include one retry at the client default interval.
        while True:
            _, log = command('tail -n 32 ' + shlex.quote(work + '/client.log'))
            if 'Established DTLS' in log or 'DTLS connected' in log:
                return
            if time.monotonic() >= deadline:
                raise RuntimeError('DTLS did not establish before the test deadline: ' + log.replace(secret, '[redacted]'))
            time.sleep(1)

    def probe_gateway(prefix, packets=3):
        if args.gateway_probe == 'dns':
            command(shlex.join(prefix + ['nslookup', 'example.com', dns]), timeout=25)
        else:
            command(shlex.join(prefix + ['ping', '-c', str(packets), '-W', '2', gateway]))

    try:
        command('command -v ' + shlex.quote(args.openconnect) + ' >/dev/null && ip netns list >/dev/null')
        status, routes = command('ip route show ' + str(TRANSPORT))
        if routes.strip():
            raise RuntimeError('The reserved test transport subnet is already in use')
        _, work = command('umask 077; mktemp -d /tmp/lansyra-vpn-test-XXXXXX')
        work = work.strip()
        script = '''#!/bin/sh
set -eu
case "$reason" in
    connect|reconnect)
        ip link set "$TUNDEV" up
        ip addr replace "$INTERNAL_IP4_ADDRESS/32" dev "$TUNDEV"
        ip route replace default dev "$TUNDEV"
        printf '%s\n' "$INTERNAL_IP4_ADDRESS" > "WORK/ready"
        ;;
esac
'''.replace('WORK', work)
        sftp = ssh.open_sftp()
        with sftp.file(work + '/vpnc.sh', 'w') as destination:
            destination.write(script)
        sftp.chmod(work + '/vpnc.sh', 0o700)
        sftp.close()
        account_attempted = True
        api.action(action='save_user', name=account, group='*', password=secret, enabled=True, access=access)
        user_id = next(row['id'] for row in api.data()['users'] if row['name'] == account)
        status, content = api.download('pin', endpoint)
        assert status == 200
        profile = configparser.ConfigParser(interpolation=None)
        profile.read_string(content.decode())
        pin = profile['VPN']['ServerPin']
        command(shlex.join(['ip', 'netns', 'add', ns]))
        created_ns = True
        command('mkdir -p /etc/netns && mkdir -m 700 ' + shlex.quote('/etc/netns/' + ns))
        dns_directory = True
        command('printf %s ' + shlex.quote('nameserver ' + dns + '\n') + ' >' + shlex.quote('/etc/netns/' + ns + '/resolv.conf'))
        setup = [
            ['ip', 'link', 'add', host_if, 'type', 'veth', 'peer', 'name', peer_if],
            ['ip', 'link', 'set', peer_if, 'netns', ns],
            ['ip', 'addr', 'add', f'{TRANSPORT[1]}/30', 'dev', host_if],
            ['ip', 'link', 'set', host_if, 'up'],
            ['ip', '-n', ns, 'link', 'set', 'lo', 'up'],
            ['ip', '-n', ns, 'addr', 'add', f'{TRANSPORT[2]}/30', 'dev', peer_if],
            ['ip', '-n', ns, 'link', 'set', peer_if, 'up'],
        ]
        for argv in setup:
            command(shlex.join(argv))
        add_transport_rules()
        passed('temporary client namespace and restricted transport are ready')
        assigned = connect(False)
        passed('real OpenConnect authentication, TLS tunnel, account pool and online session')
        if args.openclash:
            ports = ', '.join(map(str, redirect_ports))
            rule = f'''table inet {audit_table} {{
    chain observe {{
        type filter hook input priority -5; policy accept;
        iifname "vpns*" ip saddr {assigned} tcp dport {{ {ports} }} counter
    }}
}}
'''
            command('nft -f -', rule)
            audit_created = True
        prefix = ['ip', 'netns', 'exec', ns]
        if args.gateway_probe == 'icmp':
            probe_gateway(prefix)
            passed('ICMP packets cross the encrypted tunnel to the configured gateway')
        command(shlex.join(prefix + ['nslookup', 'example.com', dns]), timeout=25)
        _, http = command(shlex.join(prefix + ['curl', '-sS', '-o', '/dev/null', '-w', '%{http_code}',
                                                '--connect-timeout', '10', '--max-time', '20', 'https://example.com']), timeout=25)
        assert http.strip() == '200', http
        passed('DNS and public HTTPS traffic cross VPN forwarding and NAT')
        if args.openclash:
            _, rules = command('nft -j list table inet ' + audit_table)
            packets = sum(expr.get('counter', {}).get('packets', 0) for row in json.loads(rules)['nftables']
                          for expr in row.get('rule', {}).get('expr', []))
            assert packets > 0, 'The VPN HTTPS request did not reach an OpenClash redirect socket'
            passed('kernel counter confirms the authorized account reaches the OpenClash TCP listener')
        api.action(action='save_user', id=user_id, name=account, group='*', password='', enabled=False, access=access)
        assert not online()
        passed('disabling the account revokes its active tunnel')
        api.action(action='save_user', id=user_id, name=account, group='*', password='', enabled=True, access=access)
        connect(True)
        wait_dtls()
        probe_gateway(prefix)
        passed('re-enabled account reconnects with DTLS and exchanges packets')
        session = online()[0]
        api.action(action='disconnect', id=str(session['id']))
        assert not online()
        passed('disconnect-by-session removes the live VPN connection')
        if args.cycles:
            sample_resources()
            for cycle in range(1, args.cycles + 1):
                connect(False)
                probe_gateway(prefix, packets=1)
                api.action(action='disconnect', id=str(online()[0]['id']))
                assert not online()
                if cycle % 5 == 0 or cycle == args.cycles:
                    sample_resources()
                    print('Reconnect cycles: ' + str(cycle), flush=True)
            assert resources[-1]['fds'] <= resources[0]['fds'] + 2, resources
            passed(str(args.cycles) + ' reconnect cycles complete without accumulating server file descriptors')
    except Exception as error:
        errors.append(type(error).__name__ + ': ' + str(error))
        raise
    finally:
        initial_errors = len(errors)

        def cleanup(step):
            try:
                step()
            except Exception as error:
                errors.append('Cleanup: ' + str(error))
                print(errors[-1], flush=True)

        def delete_test_rules():
            if audit_created:
                command('nft delete table inet ' + audit_table)
            _, listing = command('nft -j list table inet fw4')
            rules = [entry['rule'] for entry in json.loads(listing)['nftables'] if 'rule' in entry]
            cleanup_commands = [f'delete rule inet fw4 {rule["chain"]} handle {int(rule["handle"])}'
                                for rule in rules if rule.get('comment') == marker and rule['chain'] in TRANSPORT_CHAIN_NAMES]
            if cleanup_commands:
                command('nft -f -', '\n'.join(cleanup_commands) + '\n')

        def delete_test_account():
            row = next((row for row in api.data()['users'] if row['name'] == account), None)
            if row:
                api.action(action='delete_user', id=row['id'])

        cleanup(stop_client)
        if account_attempted:
            cleanup(delete_test_account)
        cleanup(delete_test_rules)
        if created_ns:
            cleanup(lambda: command(shlex.join(['ip', 'link', 'del', host_if]), check=False))
            cleanup(lambda: command(shlex.join(['ip', 'netns', 'delete', ns])))
        if dns_directory:
            directory = shlex.quote('/etc/netns/' + ns)
            cleanup(lambda: command('rm -f ' + directory + '/resolv.conf && rmdir ' + directory))
        if work and re.fullmatch(r'/tmp/lansyra-vpn-test-[A-Za-z0-9]+', work):
            cleanup(lambda: command('rm -rf -- ' + shlex.quote(work)))
        if len(errors) == initial_errors:
            passed('test account, client, namespace, firewall rule and temporary files removed')
        ssh.close()
        args.output.parent.mkdir(parents=True, exist_ok=True)
        args.output.write_text(json.dumps({'run_id': marker, 'passed': len(checks), 'checks': checks, 'errors': errors,
            'access': access, 'gateway_probe': args.gateway_probe, 'reconnect_cycles': args.cycles, 'server_resource_samples': resources,
            'boundary': 'Real OpenWrt services and VPN packets; client runs in a separate router network namespace.'},
            ensure_ascii=False, indent=2) + '\n', encoding='utf-8')
    if errors:
        raise SystemExit(1)


if __name__ == '__main__':
    main()
