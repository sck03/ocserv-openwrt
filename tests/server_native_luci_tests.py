#!/usr/bin/env python3
"""Exercise the staged OpenWrt 25.12 LuCI bridge off-device."""
import argparse
import json
from pathlib import Path
import shlex
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[1]
STAGE = ROOT / 'server/openwrt/luci-app-ocserv-easy/native/root/usr/share'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('ucode', type=Path)
    parser.add_argument('module_dir', type=Path)
    parser.add_argument('fixture_backend', type=Path)
    args = parser.parse_args()
    menu = json.loads((STAGE / 'luci/menu.d/luci-app-ocserv-easy.json').read_text(encoding='utf-8'))
    page = menu['admin/vpn/ocserv']
    assert page['depends']['acl'] == ['luci-app-ocserv-easy']
    assert page['depends']['fs'] == {'/etc/config/ocserv': 'file'}
    expected = {'action', 'download', 'data', 'status', 'online', 'client-status', 'guard-status', 'guard-log', 'proxy-status', 'operation'}
    for method in expected:
        node = menu['admin/vpn/ocserv/' + method]['action']
        assert node['type'] == 'function' and node['module'] == 'luci.lansyra' and node['parameters'] == [method]
        assert node.get('post', False) == (method in {'action', 'download'})
    with tempfile.TemporaryDirectory(prefix='lansyra-luci-test-') as temporary:
        work = Path(temporary)
        environment = [str(args.ucode.resolve()), '-L', str(args.module_dir.resolve()), '-L', str(work)]
        source = (STAGE / 'ucode/luci/lansyra.uc').read_text(encoding='utf-8')
        command = 'exec /usr/libexec/lansyra-backend rpc %d'
        assert source.count(command) == 1
        replacement = 'exec ' + shlex.quote(str(args.fixture_backend.resolve())) + ' --bridge-fixture %d'
        (work / 'luci').mkdir()
        # Replace only the test subprocess executable, never its input parser.
        source = source.replace("'" + command + "'", json.dumps(replacement))
        (work / 'luci/lansyra.uc').write_text(source, encoding='utf-8')
        subprocess.run([*environment, str(ROOT / 'tests/server_native_luci_fixture.uc')], check=True, timeout=20)
        template = STAGE / 'ucode/luci/template/ocserv-easy/index.ut'
        subprocess.run([*environment, '-T', '-c', '-o', str(work / 'index.ucb'), str(template)], check=True, timeout=20)


if __name__ == '__main__':
    main()
