"""Verify the shipped configuration and management contract use the native defaults."""
import json
from pathlib import Path
import re
import unittest

ROOT = Path(__file__).resolve().parents[1]
APP = ROOT / 'server/openwrt/luci-app-ocserv-easy'
JS = APP / 'htdocs/luci-static/resources/ocserv-easy'
SHARE = APP / 'native/root/usr/share'


class ConfigTests(unittest.TestCase):
    def test_all_native_settings_have_controls_and_field_errors(self):
        source = (ROOT / 'server/native/settings.c').read_text(encoding='utf-8')
        fields = source.split('static const Field fields[]={', 1)[1].split('};', 1)[0]
        keys = set(re.findall(r'\{"(\w+)",', fields)) | {'dns', 'route_mode', 'routes'}
        form = (JS / 'settings.js').read_text(encoding='utf-8')
        controls = set(re.findall(r'(?:flag|textInput)\(\s*"(\w+)"', form))
        controls.update(re.findall(r'inputs\.(\w+)\s*=', form))
        self.assertEqual(keys, controls)
        messages = (JS / 'messages.js').read_text(encoding='utf-8')
        for error in re.findall(r'"(invalid_\w+)"', fields):
            self.assertIn(error + ':', messages)

    def test_rpc_menu_and_page_assets_match_dispatch(self):
        menu = json.loads((SHARE / 'luci/menu.d/luci-app-ocserv-easy.json').read_text(encoding='utf-8'))
        methods = {path.rsplit('/', 1)[1] for path in menu if path.startswith('admin/vpn/ocserv/')}
        dispatch = (ROOT / 'server/native/rpc_dispatch.c').read_text(encoding='utf-8')
        queries = re.search(r'query\[\]=\{([^}]+)\}', dispatch)[1]
        self.assertEqual(methods, set(re.findall(r'"([a-z-]+)"', queries)) | {'action', 'operation'})
        template = (SHARE / 'ucode/luci/template/ocserv-easy/index.ut').read_text(encoding='utf-8')
        assets = re.findall(r"'([a-z_]+)'", re.search(r'const assets = \[([^\]]+)\]', template)[1])
        self.assertCountEqual(assets, [path.stem for path in JS.glob('*.js')])
        self.assertEqual(assets[-1], 'app')
        scripts = '\n'.join((JS / (name + '.js')).read_text(encoding='utf-8') for name in assets)
        for method in methods:
            self.assertRegex(scripts, r'"' + re.escape(method) + r'(?:\?id=)?"')

    def test_server_workflow_and_recipe_default_to_ocserv_161(self):
        import importlib.util
        import sys
        from unittest.mock import patch
        spec = importlib.util.spec_from_file_location('prepare_build', ROOT / 'scripts/prepare-build.py')
        prepare = importlib.util.module_from_spec(spec)
        with patch.object(sys, 'path', [str(ROOT / 'scripts')] + sys.path):
            spec.loader.exec_module(prepare)
        recipe = (ROOT / 'server/openwrt/ocserv/Makefile').read_text(encoding='utf-8')
        version = re.search(r'(?m)^PKG_VERSION:=(.+)$', recipe).group(1)
        checksum = re.search(r'(?m)^PKG_HASH:=(.+)$', recipe).group(1)
        workflow = (ROOT / '.github/workflows/build-server.yml').read_text(encoding='utf-8')
        default = re.search(r'ocserv_version:.*?default: "([^"]+)"', workflow, re.S).group(1)
        self.assertEqual(version, '1.6.1')
        self.assertEqual(default, version)
        with patch.object(prepare, 'official_checksum', side_effect=AssertionError('unexpected network')):
            for requested in ('', '  ', default):
                self.assertEqual(prepare.selected(version, checksum, requested, '', (1, 6, 1), 'server'), (version, checksum))
            with self.assertRaises(ValueError):
                prepare.selected(version, checksum, '1.6.0', '', (1, 6, 1), 'server')

    def test_management_versions_and_public_contract_document_agree(self):
        def read(path):
            return path.read_text(encoding='utf-8')
        native_api = re.search(r'#define API_VERSION (\d+)', read(ROOT / 'server/native/backend.h'))[1]
        template = APP / 'native/root/usr/share/ucode/luci/template/ocserv-easy/index.ut'
        self.assertIn('apiVersion: ' + native_api, read(template))
        js = APP / 'htdocs/luci-static/resources/ocserv-easy'
        self.assertNotIn('options.apiVersion ||', read(js / 'api.js'))
        for page in ('app.js', 'resources.js'):
            self.assertIn('data.api_version !== api.version', read(js / page))
        contract = read(ROOT / 'docs/CONNECTION-PROFILE.md')
        self.assertEqual(set(re.findall(r'api_version: (\d+)', contract)), {native_api})

    def test_initial_uci_matches_frozen_native_default_contract(self):
        expected = json.loads(Path(__file__).with_name('server_native_policy_contract.json').read_text())['defaults']
        packaged = (ROOT / 'server/openwrt/ocserv/files/config').read_text()
        options = dict(re.findall(r"option\s+(\w+)\s+'([^']*)'", packaged))
        for key, value in options.items():
            if key in expected:
                self.assertEqual(value, expected[key], key)
        for field in ('port', 'ipaddr', 'netmask', 'max_clients', 'max_same', 'udp', 'dpd'):
            self.assertEqual(options[field], expected[field])


if __name__ == '__main__':
    unittest.main()
