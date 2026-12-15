"""Native policies in a deterministic UI fixture. Only router effects are simulated."""
import base64
from functools import cached_property
import hashlib
import json
from pathlib import Path
import re
import subprocess
import time

ROOT = Path(__file__).resolve().parents[1]
APP = ROOT / 'server/openwrt/luci-app-ocserv-easy'
PROFILES = ROOT / 'client/tests/public-profiles'
TEMPLATE = APP / 'native/root/usr/share/ucode/luci/template/ocserv-easy/index.ut'
VERSION = int(re.search(r'apiVersion:\s*(\d+)', TEMPLATE.read_text(encoding='utf-8'))[1])
TOKEN = 'local-preview-only'
PIN = re.search(r'^ServerPin=(.+)$', (PROFILES / 'pinned.vpn.fixture').read_text(), re.M)[1]
CA = (PROFILES / 'ca.pem.fixture').read_bytes()
PROXIES = {'openclash': 'OpenClash', 'nikki': 'Nikki', 'momo': 'Momo'}


class FixtureError(Exception):
    pass


def require(ok, code):
    if not ok:
        raise FixtureError(code)


class Fixture:
    def __init__(self, probe, proxy):
        self.probe = probe.resolve()
        self.proxy = proxy
        self.running = True
        self.autostart = True
        self.config = self.policy('defaults') | {'max_clients': '16', 'easy_public_url': 'https://vpn.example.com:10443'}
        self.dns = [{'ip': '10.77.0.1'}]
        self.routes = []
        self.users = [{'id': 'employee', 'name': 'employee01', 'access': 'direct', 'group': '*',
                       'password': '$6$fixtureSalt$' + 'a' * 86}]
        self.targets = self.policy('targets')
        self.profile = {'platform': 'windows', 'cert_mode': 'pin'}
        self.phase = 'disabled'
        self.guard_token = '1' * 32
        self.entries = []
        self.receipts = {}
        self.serial = 0
        self.ui_version = re.search(r'^PKG_VERSION:=(.+)$', (APP / 'Makefile').read_text(), re.M)[1].strip()

    def policy(self, method, value=None):
        request = json.dumps({'method': method, 'input': value}) + '\n'
        proc = subprocess.run([str(self.probe)], input=request, encoding='utf-8', capture_output=True, check=True, timeout=10)
        wire = json.loads(proc.stdout)
        if not wire['ok']:
            raise FixtureError(wire['error'])
        return wire['data']

    @property
    def revision(self):
        return f'{self.serial:024x}'

    @cached_property
    def configuration(self):
        settings = self.policy('settings_read', {'config': self.config, 'dns': self.dns, 'routes': self.routes})
        return {'api_version': VERSION, 'ui_version': self.ui_version, 'version': '1.6.1',
                'supported': True, 'settings_supported': True, 'installation_pending': False,
                'permissions': dict.fromkeys(('write', 'settings', 'guard'), True), 'capabilities': {'terminate': True},
                'firewall_sync': True, 'users': self.policy('users', self.users), 'settings': settings,
                'capacity': self.policy('capacity', settings), 'transport': {'mptcp_kernel': 'unavailable'},
                'offloading': {'valid': True, 'enabled': settings['account_policy'] == '1', 'owned': 0, 'external_changes': 0},
                'client_profile': self.profile, 'client_targets': self.targets, 'revision': self.revision}

    def changed(self):
        self.serial += 1
        self.__dict__.pop('configuration', None)

    def guard(self, full=False):
        enabled = self.phase != 'disabled'
        result = {'phase': self.phase, 'enabled': enabled, 'allowed_actions': []}
        if full or enabled:
            result.update(proxy=self.proxy, proxy_label=PROXIES[self.proxy], lan='192.168.19.253',
                          admin='192.168.19.2', pool='10.77.0.0/24')
        if self.phase == 'disabled' and full:
            result.update(available=True, allowed_actions=['enable'])
        if self.phase == 'enabled':
            result['allowed_actions'] = ['disable']
        if self.phase == 'pending':
            result.update(token=self.guard_token, remaining_seconds=120, allowed_actions=['disable', 'confirm'])
        return result

    def query(self, method, query):
        summary = {'running': self.running, 'online_count': 0, 'online_error': False,
                   'online_version': 'a' * 32 if self.running else 'stopped'}
        if method == 'online':
            return summary | {'online': []}
        status = summary | {'guard': self.guard(), 'recovery_pending': False,
                            'installation_pending': False, 'maintenance_pending': False}
        if method == 'status':
            return status
        if method == 'data':
            return status | self.configuration | {'autostart': self.autostart}
        if method == 'guard-status':
            return self.guard(full=True)
        if method == 'guard-log':
            return {'entries': self.entries, 'retention_hours': 24, 'max_entries': 256}
        if method == 'proxy-status':
            return {'proxy': self.proxy, 'label': PROXIES[self.proxy], 'supported': True, 'running': True,
                    'ingress_ready': None if self.proxy == 'openclash' else False, 'targets': {}}
        if method == 'client-status':
            return {'api_version': VERSION, 'revision': self.revision, 'certificates_ready': True,
                    'client_trust': {mode: {'available': True} for mode in ('pin', 'profile', 'address')}}
        if method == 'operation':
            receipt = self.receipts.get(query.get('id', [''])[0]); require(receipt, 'operation_unknown')
            return receipt
        raise FixtureError('bad_request')

    def profile_data(self, kind, server, platform):
        material = base64.b64encode(CA).decode('ascii') if kind == 'profile' else PIN
        return self.policy('client_profile', {'kind': kind, 'server': server, 'platform': platform,
                                               'config': self.config, 'dns': self.dns, 'material': material})

    def download(self, kind, server, platform):
        if kind == 'ca':
            return CA, 'ca.pem'
        return self.profile_data(kind, server, platform)['content'].encode('utf-8'), 'Lansyra.vpn'

    def settings(self, request):
        require(self.phase == 'disabled', 'guard_active')
        values = self.policy('settings', request['settings'])
        previous = self.configuration['settings']
        proposed = self.policy('settings_read', {'config': values['settings'], 'dns': values['dns'], 'routes': values['routes']})
        url = proposed.pop('easy_public_url')
        prior = {key: value for key, value in previous.items() if key != 'easy_public_url'}
        aligned = all(prior[key] == proposed[key] for key in ('port', 'udp', 'udp_port', 'account_policy', 'ipaddr', 'netmask'))
        impact = self.policy('settings_impact', {'previous': prior, 'proposed': proposed, 'running': self.running,
                                                'firewall_aligned': aligned, 'offloading': {'impact': 'none', 'preserved': 0}})
        token = hashlib.sha256((self.revision + json.dumps(values, sort_keys=True)).encode()).hexdigest()[:24]
        if request['action'] == 'settings_plan':
            return {'effect': 'settings_plan', 'impact': impact, 'impact_token': token,
                    'capacity': self.policy('capacity', values['settings']), 'bandwidth': self.policy('bandwidth', values['settings'])}
        require(request.get('impact_token', token) == token, 'stale_revision')
        require(not impact['vpn_restart'] or request.get('allow_restart') is True, 'restart_confirmation_required')
        effect = ('restarted' if self.running else 'saved') if prior != proposed else (
            'address_saved' if previous['easy_public_url'] != url else 'unchanged')
        self.config.update(values['settings'])
        self.dns, self.routes = values['dns'], values['routes']
        return {'effect': effect}

    def guard_action(self, request):
        command = request.get('command')
        require(command in self.guard(full=True)['allowed_actions'], 'busy')
        if command == 'enable':
            self.phase = 'pending'  # No procd/nft jobs are run by the fixture.
            step, code, effect = 'apply', 'pending', 'guard_queued'
        elif command == 'confirm':
            require(request.get('token') == self.guard_token, 'guard_confirmation_expired')
            self.phase = 'enabled'
            step, code, effect = 'confirmation', 'enabled', 'guard_enabled'
        else:
            self.phase = 'disabled'
            step, code, effect = 'restore', 'completed', 'guard_restoring'
        self.entries.append({'step': step, 'code': code, 'time': int(time.time())})
        return {'effect': effect}

    def apply(self, request):
        action = request['action']
        if action in ('settings_plan', 'settings'):
            return self.settings(request)
        if action in ('save_user', 'delete_user'):
            self.users = self.policy('change_user', {'users': self.users, 'request': request})['users']
            for user in self.users:
                user.setdefault('id', f'test_{self.serial}')
            return {'effect': 'updated_live' if self.running else 'saved'}
        if action == 'guard':
            return self.guard_action(request)
        if action == 'client_profile':
            kind, platform = request['cert_mode'], request['platform']
            server = self.profile_data(kind, request['server'], platform)['server']
            changed = self.config['easy_public_url'] != server or self.profile != {'platform': platform, 'cert_mode': kind}
            self.config['easy_public_url'] = server
            self.profile = {'platform': platform, 'cert_mode': kind}
            return {'effect': 'profile_settings_saved' if changed else 'unchanged'}
        if action == 'service':
            command = request['command']
            if command in ('enable', 'disable'):
                self.autostart = command == 'enable'
            else:
                require(command in ('start', 'stop', 'restart'), 'bad_action')
                self.running = command != 'stop'
            return {'effect': 'service_changed'}
        if action == 'initcerts':
            return {'effect': 'certificates_initialized'}
        if action == 'disconnect':
            return {'effect': 'disconnected'}
        raise FixtureError('bad_action')

    def action(self, request):
        require(request.get('api_version') == VERSION, 'interface_mismatch')
        require(request.get('revision') == self.revision, 'stale_revision')
        ident = request.get('operation_id') if request.get('background') else None
        if ident and ident in self.receipts:
            return self.receipts[ident]
        try:
            result = self.apply(request)
            if result['effect'] not in ('settings_plan', 'unchanged'):
                self.changed()
            reply = {'id': ident, 'phase': 'succeeded', 'result': result}
        except FixtureError as error:
            if not ident:
                raise
            reply = {'id': ident, 'phase': 'failed', 'error': str(error)}
        if not ident:
            return result
        self.receipts[ident] = reply
        return reply
