"""Verify the shipped configuration and management contract use the native defaults."""
import json
from pathlib import Path
import re
import unittest

ROOT = Path(__file__).resolve().parents[1]
APP = ROOT / 'server/openwrt/luci-app-ocserv-easy'


class ConfigTests(unittest.TestCase):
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
