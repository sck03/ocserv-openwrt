"""Opt-in bounded VPN concurrency and resource measurements on an OpenWrt test router."""
import argparse
import configparser
import copy
import ipaddress
import json
import os
from pathlib import Path
import re
import secrets
import shlex
import statistics
import time

import paramiko
from router_api_tests import RouterAPI


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--host', required=True)
    parser.add_argument('--known-hosts', type=Path, required=True)
    parser.add_argument('--traffic-address', required=True, help='Unused LAN IPv4 address for an isolated temporary HTTP target')
    parser.add_argument('--clients', type=int, default=32, help='1-128 isolated clients with separate accounts')
    parser.add_argument('--upload-kbps', type=int, default=500, help='Fixed upload share per connection, 250-4000 kbit/s')
    parser.add_argument('--download-kbps', type=int, default=500, help='Fixed download share per connection, 250-4000 kbit/s')
    parser.add_argument('--exercise', action='store_true')
    parser.add_argument('--output', type=Path, default=Path('test-results/router-resources.json'))
    args = parser.parse_args()
    password = os.environ.get('LANSYRA_ROUTER_PASSWORD')
    if (not args.exercise or password is None or not 1 <= args.clients <= 128
            or not 250 <= args.upload_kbps <= 4000 or not 250 <= args.download_kbps <= 4000):
        parser.error('--exercise, LANSYRA_ROUTER_PASSWORD, 1-128 clients and 250-4000 kbit/s upload/download shares are required')
    transfer_timeout = max(60, int(4194304 * 8 / (args.download_kbps * 1000) * 2 + 15))
    ssh = paramiko.SSHClient()
    ssh.load_host_keys(str(args.known_hosts))
    ssh.connect(args.host, username='root', password=password, look_for_keys=False, allow_agent=False, timeout=12)
    api = RouterAPI('http://' + args.host, 'root', password)
    baseline = api.data()
    if not baseline['running'] or baseline['guard']['phase'] != 'disabled' or baseline['recovery_pending']:
        ssh.close()
        raise RuntimeError('Use a running test VPN with isolation disabled and no pending recovery')
    if any(row.get('name') not in (None, '', '(none)') for row in api.api('online')['online'] or []):
        ssh.close()
        raise RuntimeError('Disconnect existing VPN users before a resource test')
    settings = copy.deepcopy(baseline['settings'])
    transport = ipaddress.IPv4Network('198.19.252.0/23')
    token = secrets.token_hex(3)
    marker = 'lansyra-res-' + token
    work = None
    clients, namespaces, accounts, checks, errors, samples = [], [], [], [], [], []
    reconnect = None
    target = str(ipaddress.IPv4Address(args.traffic_address))
    home = ipaddress.IPv4Network(settings['home_network'])
    if ipaddress.IPv4Address(target) not in home or target in (args.host, settings['direct_gateway'], settings['direct_dns']):
        ssh.close()
        raise RuntimeError('Select an unused address in the configured LAN')
    changed = False

    def command(text, input_text=None, timeout=45, check=True):
        stdin, stdout, stderr = ssh.exec_command(text, timeout=timeout)
        if input_text is not None:
            stdin.write(input_text)
            stdin.flush()
        stdin.channel.shutdown_write()
        output = stdout.read().decode('utf-8', 'replace') + stderr.read().decode('utf-8', 'replace')
        status = stdout.channel.recv_exit_status()
        if check and status:
            raise RuntimeError('Remote command failed (' + str(status) + '): ' + text[:160] + '\n' + output[-1000:])
        return status, output

    def write(path, content, mode=0o600):
        with ssh.open_sftp() as sftp:
            with sftp.file(path, 'w') as destination:
                destination.write(content)
            sftp.chmod(path, mode)

    def passed(label):
        checks.append(label)
        print('PASS ' + label, flush=True)

    def raw_resources():
        _, output = command("lua " + shlex.quote(work + '/sample.lua'))
        return json.loads(output)

    def measure(label):
        first = raw_resources()
        time.sleep(2)
        last = raw_resources()
        ticks = last['cpu_total'] - first['cpu_total']
        last['cpu_busy_percent'] = round(100 * (1 - (last['cpu_idle'] - first['cpu_idle']) / max(1, ticks)), 2)
        for prefix in ('server', 'client'):
            last[prefix + '_cpu_percent_of_machine'] = round(100 * max(0, last[prefix + '_ticks'] - first[prefix + '_ticks']) / max(1, ticks), 2)
        last['stage'] = label
        online = api.api('online')['online'] or []
        last['connections'] = sum(row.get('name', '').startswith('lr_' + token + '_') for row in online)
        last['other_sessions'] = len(online) - last['connections']
        latencies = []
        for _ in range(3):
            start = time.monotonic()
            api.api('status')
            latencies.append((time.monotonic() - start) * 1000)
        last['management_median_ms'] = round(statistics.median(latencies), 2)
        start = time.monotonic()
        command(shlex.join(['nslookup', 'example.com', args.host]), timeout=15)
        last['dns_command_ms'] = round((time.monotonic() - start) * 1000, 2)
        samples.append(last)
        if last['available_kib'] < 262144:
            raise RuntimeError('Stopped at the 256 MiB available-memory reserve')
        print(json.dumps(last, ensure_ascii=False), flush=True)
        return last

    try:
        command('command -v openconnect >/dev/null && command -v curl >/dev/null && command -v arping >/dev/null && ip netns list >/dev/null')
        _, bridge = command("ubus call network.interface.lan status | jsonfilter -e '@.l3_device'")
        bridge = bridge.strip()
        if not re.fullmatch(r'[A-Za-z0-9_.-]{1,15}', bridge):
            raise RuntimeError('Cannot identify the LAN bridge')
        command(shlex.join(['arping', '-D', '-I', bridge, '-c', '3', '-w', '4', target]))
        _, routes = command('ip route show root ' + str(transport))
        if routes.strip():
            raise RuntimeError('Reserved test transport network is in use')
        _, work = command('umask 077; mktemp -d /tmp/lansyra-resource-XXXXXX')
        work = work.strip()
        write(work + '/sample.lua', '''local fs=require 'nixio.fs'
local function read(path) local f=io.open(path);if not f then return '' end;local s=f:read('*a');f:close();return s end
local r={server_pss_kib=0,client_pss_kib=0,server_ticks=0,client_ticks=0,server_fds=0,server_processes=0,client_processes=0}
local cpu=read('/proc/stat'):match('cpu%s+([^\\n]+)');r.cpu_total=0;local i=0
for value in cpu:gmatch('%d+') do i=i+1;if i<=8 then r.cpu_total=r.cpu_total+tonumber(value) end;if i==4 then r.cpu_idle=tonumber(value) end;if i==5 then r.cpu_idle=r.cpu_idle+tonumber(value) end end
r.available_kib=tonumber(read('/proc/meminfo'):match('MemAvailable:%s*(%d+)'))
for pid in fs.dir('/proc') do
 if pid:match('^%d+$') then
  local prefix='/proc/'..pid..'/';local name=read(prefix..'comm')
  local kind=name:match('^ocserv') and 'server' or name:match('^openconnect') and 'client'
  if kind then
   r[kind..'_processes']=r[kind..'_processes']+1
   r[kind..'_pss_kib']=r[kind..'_pss_kib']+(tonumber(read(prefix..'smaps_rollup'):match('\\nPss:%s*(%d+)')) or 0)
   local fields=read(prefix..'stat'):match('^%d+ %b() (.+)') or '';local n=0
   for value in fields:gmatch('%S+') do n=n+1;if n==12 or n==13 then r[kind..'_ticks']=r[kind..'_ticks']+(tonumber(value) or 0) end end
   if kind=='server' then local entries=fs.dir(prefix..'fd');if entries then for _ in entries do r.server_fds=r.server_fds+1 end end end
  end
 end
end
print(require('luci.jsonc').stringify(r))
''')
        measure('baseline')
        desired = dict(settings, max_clients=str(args.clients), max_same='1', upload_kbps='0', download_kbps='0',
                       budget_upload_kbps=str(args.clients * args.upload_kbps), budget_download_kbps=str(args.clients * args.download_kbps))
        plan = api.action(action='settings_plan', settings=desired)
        assert not plan['impact']['firewall_reload'] and not plan['impact']['proxy_restart'], plan
        changed = True
        api.settings(desired)
        _, conf = command("sed -n '/^[rt]x-data-per-sec = /p' /var/etc/ocserv.conf")
        assert 'rx-data-per-sec = ' + str(args.upload_kbps * 125) in conf and 'tx-data-per-sec = ' + str(args.download_kbps * 125) in conf, conf
        passed('connection and bandwidth changes use the requested native rates without firewall or proxy reload')
        status, content = api.download('pin', settings['easy_public_url'])
        assert status == 200
        profile = configparser.ConfigParser(interpolation=None)
        profile.read_string(content.decode())
        pin = profile['VPN']['ServerPin']
        write(work + '/vpnc.sh', '''#!/bin/sh
set -eu
case "$reason" in
 connect|reconnect)
  ip link set "$TUNDEV" up
  ip addr replace "$INTERNAL_IP4_ADDRESS/32" dev "$TUNDEV"
  ip route replace default dev "$TUNDEV"
  ;;
esac
''', 0o700)
        # Keep the artificial transport outside local transparent-proxy hooks;
        # payload traffic still crosses the real VPN/account forwarding policy.
        for chain in ('input', 'mangle_prerouting', 'dstnat'):
            verdict = 'accept' if chain == 'input' else 'return'
            command('nft insert rule inet fw4 ' + chain + ' iifname "lr' + token + '*" ' + verdict + ' comment "' + marker + '"')
        for chain in ('mangle_output', 'nat_output'):
            command('nft insert rule inet fw4 ' + chain + ' ip daddr ' + str(transport) + ' return comment "' + marker + '"')
        target_ns, target_host, target_peer = marker + '-http', 'lh' + token, 'lp' + token
        command(shlex.join(['ip', 'netns', 'add', target_ns]))
        namespaces.append((target_ns, target_host))
        for argv in (['ip', 'link', 'add', target_host, 'type', 'veth', 'peer', 'name', target_peer],
                     ['ip', 'link', 'set', target_peer, 'netns', target_ns], ['ip', 'link', 'set', target_host, 'master', bridge],
                     ['ip', 'link', 'set', target_host, 'up'], ['ip', '-n', target_ns, 'link', 'set', 'lo', 'up'],
                     ['ip', '-n', target_ns, 'addr', 'add', target + '/' + str(home.prefixlen), 'dev', target_peer],
                     ['ip', '-n', target_ns, 'link', 'set', target_peer, 'up'],
                     ['ip', '-n', target_ns, 'route', 'add', 'default', 'via', args.host]):
            command(shlex.join(argv))
        command('mkdir -m 700 ' + shlex.quote(work + '/http') + ' && dd if=/dev/urandom of=' +
                shlex.quote(work + '/http/payload.bin') + ' bs=1024 count=4096 2>/dev/null')
        argv = ['ip', 'netns', 'exec', target_ns, 'uhttpd', '-f', '-p', target + ':18080', '-h', work + '/http',
                '-c', '/dev/null', '-N', '128', '-T', str(transfer_timeout), '-D', '-S']
        command(shlex.join(argv) + ' >' + shlex.quote(work + '/httpd.log') + ' 2>&1 </dev/null &')
        stages = sorted({n for n in (1, 4, 8, 16, 32, 64, args.clients) if n <= args.clients})
        for count in stages:
            while len(clients) < count:
                index = len(clients)
                account, secret = 'lr_' + token + '_' + str(index), secrets.token_urlsafe(24)
                api.action(action='save_user', name=account, group='*', password=secret, enabled=True, access='direct')
                accounts.append(account)
                ns = marker + '-' + str(index)
                host_if, peer_if = 'lr' + token + str(index) + 'h', 'lr' + token + str(index) + 'p'
                command(shlex.join(['ip', 'netns', 'add', ns]))
                clients.append((ns, host_if))
                namespaces.append((ns, host_if))
                host_ip = str(transport.network_address + index * 4 + 1)
                peer_ip = str(transport.network_address + index * 4 + 2)
                for argv in ([ 'ip', 'link', 'add', host_if, 'type', 'veth', 'peer', 'name', peer_if ],
                             ['ip', 'link', 'set', peer_if, 'netns', ns], ['ip', 'addr', 'add', host_ip + '/30', 'dev', host_if],
                             ['ip', 'link', 'set', host_if, 'up'], ['ip', '-n', ns, 'link', 'set', 'lo', 'up'],
                             ['ip', '-n', ns, 'addr', 'add', peer_ip + '/30', 'dev', peer_if], ['ip', '-n', ns, 'link', 'set', peer_if, 'up']):
                    command(shlex.join(argv))
                argv = ['ip', 'netns', 'exec', ns, 'openconnect', '--protocol=anyconnect', '--non-inter', '--passwd-on-stdin',
                        '--user=' + account, '--servercert=' + pin, '--script=' + work + '/vpnc.sh', '--interface=lr-vpn',
                        '--background', '--no-dtls', '--no-proxy', 'https://' + host_ip + ':' + settings['port']]
                reconnect = (ns, argv, secret, work + '/' + str(index) + '.log')
                code, _ = command(shlex.join(argv) + ' >' + shlex.quote(work + '/' + str(index) + '.log') + ' 2>&1', secret + '\n', check=False)
                if code:
                    _, log = command('tail -n 12 ' + shlex.quote(work + '/' + str(index) + '.log'))
                    _, diagnosis = command("occtl -j show status; logread -e ocserv | tail -n 16; cat /proc/$(cat /var/run/ocserv.pid)/limits; ls /proc/$(cat /var/run/ocserv.pid)/fd | wc -l", check=False)
                    measure(str(len(clients) - 1) + '-connection-failure')
                    raise RuntimeError('Client connection failed: ' + log.replace(secret, '[redacted]') + diagnosis)
                for attempt in range(10):
                    code, ping = command(shlex.join(['ip', 'netns', 'exec', ns, 'ping', '-c', '1', '-W', '2', target]), check=False)
                    if code == 0:
                        break
                    time.sleep(.5)
                else:
                    _, log = command('tail -n 25 ' + shlex.quote(work + '/' + str(index) + '.log'))
                    _, routes = command(shlex.join(['ip', '-n', ns, 'route', 'show']))
                    raise RuntimeError('Tunnel traffic failed: ' + ping + routes + log.replace(secret, '[redacted]'))
                if len(clients) % 8 == 0:
                    print('Connected ' + str(len(clients)) + ' separate accounts', flush=True)
            # The management snapshot is cached independently of tunnel setup.
            deadline = time.monotonic() + 15
            while sum(row.get('name', '').startswith('lr_' + token + '_') for row in api.api('online')['online'] or []) != count and time.monotonic() < deadline:
                time.sleep(.5)
            sample = measure(str(count) + '-idle')
            assert sample['connections'] == count, sample
        passed(str(args.clients) + ' distinct accounts connected together and each tunnel exchanged packets')
        ns, argv, secret, log_path = reconnect
        command('ip netns pids ' + shlex.quote(ns) + ' | while read -r pid; do kill -INT "$pid"; done')
        time.sleep(1)
        argv = [value for value in argv if value != '--no-dtls']
        command(shlex.join(argv) + ' >' + shlex.quote(log_path) + ' 2>&1', secret + '\n')
        for attempt in range(30):
            command(shlex.join(['ip', 'netns', 'exec', ns, 'ping', '-c', '1', '-W', '2', target]), check=False)
            _, log = command('cat ' + shlex.quote(log_path))
            if 'Established DTLS' in log or 'DTLS connected' in log:
                break
            time.sleep(.5)
        else:
            raise RuntimeError('DTLS did not establish after replacing a full-capacity session: ' + log.replace(secret, '[redacted]'))
        assert measure(str(args.clients) + '-dtls-replacement')['connections'] == args.clients
        passed('releasing one full-capacity slot admits a replacement and DTLS remains usable at the limit')
        ns = clients[0][0]
        _, transfer = command(shlex.join(['ip', 'netns', 'exec', ns, 'curl', '-fsS', '--max-time', str(transfer_timeout), '-o', '/dev/null',
                                        '-w', '%{size_download} %{time_total}', 'http://' + target + ':18080/payload.bin']), timeout=transfer_timeout + 5)
        size, seconds = map(float, transfer.split())
        kbps = size * 8 / seconds / 1000
        assert size == 4194304 and args.download_kbps * .5 <= kbps <= args.download_kbps * 1.3, transfer
        samples.append({'stage':'single-transfer', 'bytes':int(size), 'seconds':seconds, 'effective_kbps':round(kbps, 2), 'configured_kbps':args.download_kbps})
        passed('a real 4 MiB download obeys the ' + str(args.download_kbps) + ' kbit/s per-connection budget share')
        traffic = ['#!/bin/sh', 'set -u']
        for index, (ns, _) in enumerate(clients):
            argv = ['ip', 'netns', 'exec', ns, 'curl', '-fsS', '--max-time', str(transfer_timeout), '-o', '/dev/null',
                    '-w', '%{size_download} %{time_total}', 'http://' + target + ':18080/payload.bin']
            traffic.append('(' + shlex.join(argv) + ' >' + shlex.quote(work + '/' + str(index) + '.transfer') + '; echo $? >' + shlex.quote(work + '/' + str(index) + '.exit') + ') &')
        traffic += ['wait', ': >' + shlex.quote(work + '/done')]
        write(work + '/traffic.sh', '\n'.join(traffic) + '\n', 0o700)
        command('nohup sh ' + shlex.quote(work + '/traffic.sh') + ' >' + shlex.quote(work + '/traffic.log') + ' 2>&1 </dev/null &')
        time.sleep(3)
        measure(str(args.clients) + '-downloading')
        deadline = time.monotonic() + transfer_timeout + 10
        next_sample = time.monotonic() + 8
        while time.monotonic() < deadline:
            if command('test -f ' + shlex.quote(work + '/done'), check=False)[0] == 0:
                break
            if time.monotonic() >= next_sample:
                measure(str(args.clients) + '-downloading')
                next_sample = time.monotonic() + 8
            time.sleep(2)
        else:
            raise RuntimeError('Parallel traffic did not finish within its bandwidth-adjusted deadline')
        transfers = []
        for index in range(len(clients)):
            _, code = command('cat ' + shlex.quote(work + '/' + str(index) + '.exit'))
            assert code.strip() == '0', (index, code)
            _, text = command('cat ' + shlex.quote(work + '/' + str(index) + '.transfer'))
            transferred, duration = map(float, text.split())
            assert transferred == 4194304 and duration > 0, (index, text)
            transfers.append((transferred, duration))
        samples.append({'stage':'parallel-transfer', 'connections':len(clients),
                        'bytes':int(sum(row[0] for row in transfers)),
                        'slowest_seconds':max(row[1] for row in transfers),
                        'aggregate_kbps':round(sum(row[0] for row in transfers)*8/max(row[1] for row in transfers)/1000, 2)})
        measure(str(args.clients) + '-after-transfer')
        passed('all parallel downloads completed while router DNS and management remained responsive')
    except Exception as error:
        errors.append(type(error).__name__ + ': ' + str(error))
    finally:
        def cleanup(action):
            try:
                action()
            except Exception as error:
                errors.append('Cleanup: ' + str(error))
        for ns, host_if in reversed(namespaces):
            cleanup(lambda ns=ns: command('ip netns pids ' + shlex.quote(ns) + ' | while read -r pid; do kill -TERM "$pid" 2>/dev/null || true; done'))
            cleanup(lambda host_if=host_if: command(shlex.join(['ip', 'link', 'del', host_if]), check=False))
            cleanup(lambda ns=ns: command(shlex.join(['ip', 'netns', 'delete', ns])))
        def remove_account(name):
            # Anonymous UCI section IDs may change when earlier rows are deleted.
            user = next((row for row in api.data()['users'] if row['name'] == name), None)
            if user:
                api.action(action='delete_user', id=user['id'])
        for index, name in enumerate(accounts):
            cleanup(lambda name=name: remove_account(name))
            if (index + 1) % 16 == 0:
                print('Removed ' + str(index + 1) + ' test accounts', flush=True)
        for chain in ('input', 'mangle_prerouting', 'dstnat', 'mangle_output', 'nat_output'):
            _, rules = command('nft -a list chain inet fw4 ' + chain, check=False)
            for line in rules.splitlines():
                if 'comment "' + marker + '"' in line:
                    handle = re.search(r'# handle (\d+)', line)
                    if handle:
                        cleanup(lambda chain=chain, handle=handle: command('nft delete rule inet fw4 ' + chain + ' handle ' + handle[1]))
        if changed:
            cleanup(lambda: api.settings(settings))
        if work:
            cleanup(lambda: measure('restored'))
            if re.fullmatch(r'/tmp/lansyra-resource-[A-Za-z0-9]+', work):
                cleanup(lambda: command('rm -rf -- ' + shlex.quote(work)))
        ssh.close()
        args.output.parent.mkdir(parents=True, exist_ok=True)
        args.output.write_text(json.dumps({'run_id':marker, 'clients':args.clients, 'upload_kbps':args.upload_kbps, 'download_kbps':args.download_kbps, 'checks':checks, 'errors':errors, 'samples':samples,
            'boundary':'Clients and server share one N1; this measures bounded TLS test load, not independent WAN throughput or a long-duration capacity guarantee.'},
            ensure_ascii=False, indent=2) + '\n', encoding='utf-8')
    if errors:
        raise SystemExit('; '.join(errors))


if __name__ == '__main__':
    main()
