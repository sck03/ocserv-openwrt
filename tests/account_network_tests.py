"""Linux namespace integration: actual nftables, source routing and packet paths.

Requires root, ip-full, nftables and lupa. Creates and removes only private
namespaces. The proxy is a transparent-proxy fixture, not an OpenClash core.
"""
import json
import os
from pathlib import Path
import socket
import socketserver
import subprocess
import sys
import threading
import time
import uuid

ROOT = Path(__file__).resolve().parents[1]


def server():
    label = sys.argv[2]

    class TCP(socketserver.BaseRequestHandler):
        def handle(self):
            self.request.recv(256)
            self.request.sendall(json.dumps({'server': label, 'peer': self.client_address[0]}).encode())

    class UDP(socketserver.BaseRequestHandler):
        def handle(self):
            self.request[1].sendto(label.encode(), self.client_address)

    ports = (18080, 18082, 53) if label == 'lan' else (18081, 1053)
    for port in ports:
        service = socketserver.ThreadingTCPServer(('0.0.0.0', port), TCP)
        threading.Thread(target=service.serve_forever, daemon=True).start()
    service = socketserver.ThreadingUDPServer(('0.0.0.0', 53 if label == 'lan' else 1053), UDP)
    service.serve_forever()


def request():
    kind, address, port = sys.argv[2:5]
    family = socket.AF_INET6 if ':' in address else socket.AF_INET
    with socket.socket(family, socket.SOCK_DGRAM if kind == 'udp' else socket.SOCK_STREAM) as sock:
        sock.settimeout(0.7)
        try:
            if len(sys.argv) > 5:
                sock.bind((sys.argv[5], 0))
            sock.connect((address, int(port)))
            sock.send(b'probe')
            print(sock.recv(2048).decode())
        except OSError:
            sys.exit(3)


def main():
    if sys.platform != 'linux' or os.geteuid() != 0:
        raise SystemExit('Run with root on Linux (isolated namespaces only).')
    from lupa.lua51 import LuaRuntime
    from lua_json import install
    from lua_modules import install_modules

    prefix = 'lansyra-test-' + uuid.uuid4().hex[:8]
    names = {name: prefix + '-' + name for name in ('router', 'direct', 'proxy', 'lan')}
    created, processes, checks, mutations = [], [], [], []

    def command(argv, check=True, text=None):
        result = subprocess.run(argv, input=text, text=True, capture_output=True, timeout=10)
        if check and result.returncode:
            raise AssertionError((argv, result.returncode, result.stderr))
        return result

    def run(name, argv, **kwargs):
        return command(['ip', 'netns', 'exec', names[name], *argv], **kwargs)

    def nft(text):
        run('router', ['nft', '-f', '-'], text=text)

    def probe(name, address, port=18080, kind='tcp', source=None, blocked=False):
        args = [sys.executable, str(Path(__file__).resolve()), '--request', kind, address, str(port)]
        if source:
            args.append(source)
        result = run(name, args, check=False)
        if blocked:
            assert result.returncode == 3, (name, address, port, result.stdout, result.stderr)
        else:
            assert result.returncode == 0, (name, address, port, result.stdout, result.stderr)
        return result.stdout.strip()

    try:
        for name in names.values():
            command(['ip', 'netns', 'add', name]); created.append(name)
        for name in names:
            run(name, ['ip', 'link', 'set', 'lo', 'up'])
        for name, interface, gateway, client in (
            ('direct', 'vpns1', '10.77.0.1', '10.77.0.5'),
            ('proxy', 'vpns2', '10.78.0.1', '10.78.0.5'),
            ('lan', 'br-lan', '192.168.19.2', '192.168.19.1'),
        ):
            run('router', ['ip', 'link', 'add', interface, 'type', 'veth', 'peer', 'name', 'peer'])
            run('router', ['ip', 'link', 'set', 'peer', 'netns', names[name]])
            run(name, ['ip', 'link', 'set', 'peer', 'name', 'eth0'])
            for ns, dev, address in (('router', interface, gateway), (name, 'eth0', client)):
                run(ns, ['ip', 'addr', 'add', address + '/24', 'dev', dev])
                run(ns, ['ip', 'link', 'set', dev, 'up'])
            if name != 'lan':
                run(name, ['ip', 'route', 'add', 'default', 'via', gateway])
        run('lan', ['ip', 'addr', 'add', '192.168.19.10/32', 'dev', 'lo'])
        run('lan', ['ip', 'addr', 'add', '198.51.100.10/32', 'dev', 'lo'])
        run('router', ['ip', 'route', 'add', 'default', 'via', '192.168.19.1'])
        run('router', ['sysctl', '-qw', 'net.ipv4.ip_forward=1'])
        for dev in ('all', 'default', 'vpns1', 'vpns2', 'br-lan'):
            run('router', ['sysctl', '-qw', 'net.ipv4.conf.' + dev + '.rp_filter=0'])

        lua = LuaRuntime(unpack_returned_tuples=True)
        install(lua); install_modules(lua)
        lua.execute('''
            files={}
            package.loaded["luci.jsonc"]={parse=TEST_JSON_DECODE,stringify=TEST_JSON_ENCODE}
            package.loaded["ocserv.storage"]={
                read=function(path)return files[path]end,
                atomic=function(path,value)files[path]=value end,
                remove=function(path)files[path]=nil end}
        ''')

        def process(argv, timeout=None):
            args = [argv[i] for i in range(1, len(argv) + 1)]
            args[0] = 'ip'
            if '-j' not in args:
                mutations.append(args)
            result = run('router', args, check=False)
            return result.returncode, result.stdout + result.stderr

        lua.globals().RUN = process
        lua.execute('''
            package.loaded["ocserv.process"]={run=function(...)return RUN(...)end}
            logic=require "ocserv.logic"; access=require "ocserv.access"; routing=require "ocserv.access_routes"
            s=logic.settings({},{{ip="10.78.0.1"}},{});s.account_policy="1";s.ipaddr="10.77.0.0"
            s.home_network="192.168.19.0/24";s.direct_gateway="192.168.19.1";s.direct_dns="192.168.19.1"
        ''')
        rules = lua.eval('access.nft(s,"br-lan")')
        run('router', ['nft', '-c', '-f', '-'], text=rules); nft(rules)

        def gate():
            mutations.append(['gate'])
            nft('flush set inet lansyra_access direct\nflush set inet lansyra_access proxy\n')

        lua.globals().GATE = gate
        def apply():
            ok, error = lua.eval('function() local ok,err=pcall(routing.apply,s,"br-lan","192.168.19.2",function()GATE()end);return ok,err end')()
            if not ok:
                raise AssertionError((error['code'], run('router', ['ip', '-j', 'rule', 'show']).stdout,
                                      run('router', ['ip', '-j', 'route', 'show', 'table', '177']).stdout))
        apply()
        assert mutations[0] == ['gate']
        count = len(mutations); apply(); assert len(mutations) == count
        run('router', ['ip', 'rule', 'add', 'priority', '1000', 'table', 'main'])
        ok, error = lua.eval('function()return pcall(routing.apply,s,"br-lan","192.168.19.2",GATE)end')()
        assert not ok and error['code'] == 'access_route_conflict'
        run('router', ['ip', 'rule', 'del', 'priority', '1000', 'table', 'main'])
        checks.append('earlier unmarked routing rules are rejected instead of silently overriding the selected gateway')
        checks.append('real source rules are idempotent and route changes gate traffic first')
        indices = {name: json.loads(run('router', ['ip', '-j', 'link', 'show', dev]).stdout)[0]['ifindex']
                   for name, dev in (('direct', 'vpns1'), ('proxy', 'vpns2'))}

        def bind(name):
            address = '10.77.0.5' if name == 'direct' else '10.78.0.5'
            nft(f'add element inet lansyra_access {name} {{ {indices[name]} . {address} }}\n')

        # Representative REDIRECT, DNS interception and TUN policy routing.
        nft('''table inet proxy_fixture {
          chain proxy_redirect { type nat hook prerouting priority -100; policy accept;
            iifname "vpns*" ip saddr != 10.77.0.0/24 ip daddr != 192.168.19.0/24 tcp dport 18080 redirect to :18081
            iifname "vpns*" ip saddr != 10.77.0.0/24 meta l4proto {tcp,udp} th dport 53 redirect to :1053
          }
          chain proxy_mark { type filter hook prerouting priority -150; policy accept;
            iifname "vpns*" tcp dport 18082 meta mark set 0x162
          }
        }''')
        run('router', ['ip', 'route', 'add', 'local', 'default', 'dev', 'lo', 'table', '178'])
        run('router', ['ip', 'rule', 'add', 'priority', '1888', 'fwmark', '0x162', 'table', '178'])
        for name in ('lan', 'router'):
            label = 'lan' if name == 'lan' else 'proxy'
            processes.append(subprocess.Popen(['ip', 'netns', 'exec', names[name], sys.executable,
                str(Path(__file__).resolve()), '--server', label], stdout=subprocess.DEVNULL))
        for _ in range(30):
            ready = run('lan', ['ss', '-ltnH']).stdout
            if ':18080 ' in ready and ':18081 ' in run('router', ['ss', '-ltnH']).stdout:
                break
            time.sleep(0.05)
        else:
            raise AssertionError('Fixture listeners failed to start')

        probe('direct', '192.168.19.10', blocked=True)
        bind('direct'); bind('proxy')
        for name in ('direct', 'proxy'):
            response = json.loads(probe(name, '192.168.19.10'))
            assert response == {'server': 'lan', 'peer': '192.168.19.2'}, response
        assert json.loads(probe('direct', '198.51.100.10'))['server'] == 'lan'
        assert json.loads(probe('proxy', '198.51.100.10'))['server'] == 'proxy'
        assert json.loads(probe('direct', '198.51.100.10', 18082))['server'] == 'lan'
        checks.append('both accounts reach home LAN with SNAT; only authorized traffic reaches the proxy; marks cannot redirect direct traffic')
        for kind in ('tcp', 'udp'):
            response = probe('direct', '203.0.113.53', 53, kind)
            assert response == 'lan' if kind == 'udp' else json.loads(response)['server'] == 'lan'
            response = probe('proxy', '203.0.113.53', 53, kind)
            assert response == 'proxy' if kind == 'udp' else json.loads(response)['server'] == 'proxy'
        probe('direct', '192.168.19.2', 18081, blocked=True)
        checks.append('TCP/UDP DNS uses the selected resolver and direct users cannot access local proxy listeners')
        run('direct', ['ip', 'addr', 'add', '10.78.0.6/32', 'dev', 'eth0'])
        probe('direct', '192.168.19.10', source='10.78.0.6', blocked=True)
        run('router', ['ip', '-6', 'addr', 'add', 'fd77::1/64', 'dev', 'vpns1', 'nodad'])
        run('direct', ['ip', '-6', 'addr', 'add', 'fd77::5/64', 'dev', 'eth0', 'nodad'])
        probe('direct', 'fd77::1', 18081, blocked=True)
        nft(rules)
        assert json.loads(probe('proxy', '198.51.100.10'))['server'] == 'proxy'
        checks.append('spoofed sources and IPv6 are blocked, while nft reload preserves legitimate bindings')

        run('router', ['ip', 'rule', 'del', 'priority', '1101'])
        apply(); probe('direct', '198.51.100.10', blocked=True)
        bind('direct'); bind('proxy')
        assert json.loads(probe('direct', '198.51.100.10'))['server'] == 'lan'
        run('router', ['ip', 'route', 'add', '203.0.113.0/24', 'dev', 'br-lan', 'table', '177'])
        ok, error = lua.eval('function()return pcall(routing.clear)end')()
        assert not ok and error['code'] == 'access_route_conflict'
        assert '203.0.113.0/24' in run('router', ['ip', 'route', 'show', 'table', '177']).stdout
        run('router', ['ip', 'route', 'del', '203.0.113.0/24', 'dev', 'br-lan', 'table', '177'])
        checks.append('missing source rules require rebinding; externally added routes are preserved and reported as conflicts')
        for _ in range(2):
            nft(f'destroy element inet lansyra_access proxy {{ {indices["proxy"]} . 10.78.0.5 }}\n')
        probe('proxy', '198.51.100.10', blocked=True)
        nft('delete table inet proxy_fixture')
        assert json.loads(probe('direct', '198.51.100.10'))['server'] == 'lan'
        gate(); lua.execute('routing.clear()')
        assert not json.loads(run('router', ['ip', '-j', 'route', 'show', 'table', '177']).stdout)
        checks.append('revocation blocks the old session; direct access survives proxy shutdown; owned routes are removed')
        print(json.dumps({'passed': len(checks), 'checks': checks}))
    finally:
        for process in processes:
            process.terminate()
        for process in processes:
            try:
                process.wait(timeout=3)
            except subprocess.TimeoutExpired:
                process.kill(); process.wait()
        for name in reversed(created):
            command(['ip', 'netns', 'del', name], check=False)


if __name__ == '__main__':
    if len(sys.argv) > 1 and sys.argv[1] == '--server':
        server()
    elif len(sys.argv) > 1 and sys.argv[1] == '--request':
        request()
    else:
        main()
