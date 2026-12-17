"""Exercise production maintenance in a private tree with simulated APK/procd."""
from pathlib import Path
import hashlib
import os
import re
import shutil
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[1]
SHELL = os.environ.get('LANSYRA_FIXTURE_SH', shutil.which('sh'))
OLD = ('ocserv-1.6.1-r4', 'luci-app-ocserv-easy-0.18.0-r1', 'lansyra-backend-0.18.0-r1')
NEW = ('lansyra-backend-0.18.0-r2', 'luci-app-ocserv-easy-0.18.0-r2', 'ocserv-1.6.1-r6')


@unittest.skipUnless(SHELL, 'POSIX shell required')
class Installer(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory(prefix='lansyra-native-install-')
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name).resolve()
        self.bundle, self.previous = self.root / 'bundle', self.root / 'previous'
        for name in ('etc/config', 'etc/init.d', 'etc/ocserv', 'root', 'tmp', 'bin', 'state', 'bundle', 'previous'):
            (self.root / name).mkdir(parents=True)
        self.env = dict(os.environ, FIXTURE=self.root.as_posix(), SHELL=SHELL,
                        PATH=str(self.root / 'bin') + os.pathsep + os.environ['PATH'])
        self.env.pop('OCSERV_EASY_LOCK_OWNER', None)
        self.config = self.root / 'etc/config/ocserv'
        self.config.write_bytes(b'account and settings fixture\n')
        (self.root / 'etc/config/firewall').write_bytes(b'admin firewall fixture\n')
        self.put('etc/ocserv/server-key.pem', 'untouched private fixture\n')
        self.script('bin/id', 'echo 0')
        self.script('bin/uci', 'exit 0')
        self.script('bin/sync', 'exit 0')
        self.script('bin/apk', '''
state=$FIXTURE/state
case "$1" in
    update)
        printf 'apk update\\n' >> "$FIXTURE/trace"
        [ "${FAIL_UPDATE:-0}" = 0 ] || exit 1
        touch "$state/.updated" ;;
    info)
        for version in "$state"/* "$state"/.*; do
            [ -f "$version" ] || continue
            name=${version##*/}
            [ "$3" != "$name" ] && [ "$3" != "$name=$(cat "$version")" ] || exit 0
        done
        exit 1 ;;
    add)
        shift
        simulate=0 offline=0
        for item; do
            case "$item" in --simulate) simulate=1 ;; --no-network) offline=1 ;; esac
        done
        if [ "$simulate" = 1 ]; then
            [ "$offline:${NEED_DOWNLOAD:-0}" != 1:1 ] || [ -f "$state/.updated" ] || exit 1
            exit 0
        fi
        [ "${REQUIRE_OFFLINE:-0}" != 1 ] || [ "$offline" = 1 ] || exit 1
        while [ "$#" -gt 0 ]; do
            case "$1" in
                --*) ;;
                *.apk)
                    base=${1##*/}; base=${base%.apk}
                    name=${base%-[0-9]*-r[0-9]*}
                    printf '%s\\n' "${base#"$name"-}" > "$state/$name"
                    printf 'apk %s\\n' "$base" >> "$FIXTURE/trace" ;;
                *) exit 2 ;;
            esac
            shift
        done
        [ -f "$FIXTURE/etc/config/ocserv" ] || printf 'factory config' > "$FIXTURE/etc/config/ocserv" ;;
    del)
        shift
        [ "$1" != --simulate ] || exit 0
        [ "${FAIL_DEL:-0}" = 0 ] || exit 1
        for package; do rm -f "$state/$package"; done ;;
    *) exit 2 ;;
esac
''')
        self.script('bundle/lansyra-maintenance', '''
case "$1" in
    owns) [ "$2" = "$OCSERV_EASY_LOCK_OWNER" ] ;;
    lock) shift; OCSERV_EASY_LOCK_OWNER=$$; export OCSERV_EASY_LOCK_OWNER; exec "$@" ;;
    run) shift 2; exec "$@" ;;
    running) [ -f "$FIXTURE/state/$2.running" ] ;;
    replace) cmp -s "$3" "$4" && cp "$2" "$3" ;;
    *) exit 2 ;;
esac
''')
        init = '''
name=${0##*/}
case "$1" in
    enable) touch "$FIXTURE/state/$name.enabled" ;;
    disable) rm -f "$FIXTURE/state/$name.enabled" ;;
    enabled) [ -f "$FIXTURE/state/$name.enabled" ] ;;
    start|restart) touch "$FIXTURE/state/$name.running" ;;
    stop) rm -f "$FIXTURE/state/$name.running" ;;
    reload) [ "$name" = firewall ] ;;
    initcerts) [ "${FAIL_CERT:-0}" = 0 ] ;;
    *) exit 2 ;;
esac
'''
        for name in ('ocserv', 'ocserv-easy-guard', 'rpcd', 'firewall'):
            self.script('etc/init.d/' + name, init)
        self.script('usr/libexec/ocserv-render', 'exit 0')
        self.script('usr/libexec/lansyra-backend', '''
case "$1" in
    --version) echo "lansyra-backend API 10" ;;
    install-network) cp "$2" "$3"; printf 'VPN zone fixture\\n' >> "$3" ;;
    uninstall-network) sed -i '/^VPN zone fixture$/d' "$2/firewall" ;;
    *) exit 2 ;;
esac
''')
        self.script('sbin/fw4', '[ "$1" = check ] && [ "${FAIL_FW4:-0}" = 0 ]')
        self.script('usr/bin/occtl', 'test -f "$FIXTURE/state/ocserv.running"')
        self.script('bundle/preflight.sh', 'echo aarch64_generic')
        self.put('bundle/APK-ARCHITECTURES', 'aarch64_generic\n')
        self.put('trace', '')
        for base in OLD + NEW:
            self.put(('previous/' if base in OLD else 'bundle/') + base + '.apk', base + '\n')
        for base in OLD:
            name, version = re.fullmatch(r'(.+)-(\d.+-r\d+)', base).groups()
            self.put('state/' + name, version + '\n')
        for name in ('ocserv.running', 'ocserv.enabled', 'ocserv-easy-guard.running'):
            self.put('state/' + name, '')
        # Redirect all system paths before the script can be executed. The
        # real commands are never pointed at an installed application's data.
        self.maintenance_script('install.sh', 'server/tools/install-native.sh')
        self.maintenance_script('uninstall.sh', 'server/openwrt/luci-app-ocserv-easy/native/root/usr/sbin/lansyra-uninstall')
        self.manifest(self.bundle)
        self.manifest(self.previous)
        self.record = self.root / 'etc/ocserv/easy-upgrade-pending'

    def put(self, name, content):
        path = self.root / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(content.encode('utf-8'))
        return path

    def script(self, name, content):
        self.put(name, '#!/bin/sh\nset -eu\n' + content + '\n').chmod(0o755)

    def maintenance_script(self, name, source_path):
        source = (ROOT / source_path).read_text(encoding='utf-8')
        source = re.sub(r'(?<![A-Za-z\d])/(?:etc|var|usr|tmp|root|sbin)/',
                        lambda m: self.root.as_posix() + m[0], source)
        source = source.replace('/bin/sh', SHELL.replace('\\', '/'))
        self.put('bundle/' + name, source)

    @staticmethod
    def manifest(folder):
        rows = [f'{hashlib.sha256(p.read_bytes()).hexdigest()}  {p.name}\n' for p in sorted(folder.iterdir())]
        (folder / 'SHA256SUMS').write_bytes(''.join(rows).encode('ascii'))

    def invoke(self, *args, ok=True, command='install.sh', **env):
        run = subprocess.run([SHELL, command, *args], cwd=self.bundle, env=dict(self.env, **env),
                             stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=25)
        self.assertEqual(run.returncode == 0, ok, run.stdout.decode(errors='replace'))
        return run

    def stage(self, **kwargs):
        return self.invoke('--stage-upgrade', self.previous.as_posix(), **kwargs)

    def version(self, name):
        return (self.root / 'state' / name).read_text().strip()

    def test_stage_and_rollback_restore_exact_old_software_and_service_state(self):
        self.stage()
        self.assertEqual(self.version('ocserv'), '1.6.1-r6')
        self.assertTrue(self.record.is_dir())
        self.invoke('--recover')
        self.assertEqual(self.version('ocserv'), '1.6.1-r4')
        self.assertTrue((self.root / 'state/ocserv-easy-guard.running').exists())
        self.assertFalse((self.root / 'state/ocserv-easy-guard.enabled').exists())
        self.assertEqual(self.version('lansyra-backend'), '0.18.0-r1')
        self.assertFalse(self.record.exists())
        self.assertEqual(self.config.read_bytes(), b'account and settings fixture\n')

    def test_complete_upgrade_stays_offline_when_repositories_are_unavailable(self):
        self.stage(FAIL_UPDATE='1', REQUIRE_OFFLINE='1')
        self.assertNotIn('apk update', (self.root / 'trace').read_text())
        self.assertTrue(self.record.is_dir())
        self.assertEqual(self.version('lansyra-backend'), '0.18.0-r2')

    def test_missing_dependencies_refresh_repositories_before_installing(self):
        self.stage(NEED_DOWNLOAD='1')
        trace = (self.root / 'trace').read_text()
        self.assertLess(trace.index('apk update'), trace.index('apk lansyra-backend'))
        self.assertTrue(self.record.is_dir())

    def test_unavailable_required_dependency_preserves_original_installation(self):
        self.stage(NEED_DOWNLOAD='1', FAIL_UPDATE='1', ok=False)
        self.assertFalse(self.record.exists())
        self.assertEqual(self.version('lansyra-backend'), '0.18.0-r1')
        self.assertTrue((self.root / 'state/ocserv.running').exists())
        self.assertEqual(self.config.read_bytes(), b'account and settings fixture\n')

    def test_commit_preserves_original_stopped_state_and_archives_rollback(self):
        (self.root / 'state/ocserv.running').unlink()
        self.stage()
        self.invoke('--commit-upgrade')
        self.assertFalse((self.root / 'state/ocserv.running').exists())
        self.assertTrue(list((self.root / 'root').glob('*/previous-apks/ocserv-1.6.1-r4.apk')))
        self.assertTrue(list((self.root / 'root').glob('*/previous-apks/lansyra-backend-0.18.0-r1.apk')))
        self.assertFalse(self.record.exists())

    def test_recovery_does_not_overwrite_a_later_admin_edit(self):
        self.stage()
        self.config.write_bytes(b'external edit\n')
        self.invoke('--recover', ok=False)
        self.assertEqual(self.config.read_bytes(), b'external edit\n')
        self.assertTrue(self.record.is_dir())
        self.assertEqual(self.version('ocserv'), '1.6.1-r6')

    def test_post_install_failure_automatically_runs_rollback(self):
        self.stage(FAIL_CERT='1', ok=False)
        self.assertIn('apk ocserv-1.6.1-r6', (self.root / 'trace').read_text())
        self.assertEqual(self.version('ocserv'), '1.6.1-r4')
        self.assertFalse(self.record.exists())

    def test_upgrade_requires_native_backend_before_any_changes(self):
        (self.root / 'state/lansyra-backend').unlink()
        self.stage(ok=False)
        self.assertFalse(self.record.exists())
        self.assertTrue((self.root / 'state/ocserv.running').exists())
        self.assertEqual(self.version('ocserv'), '1.6.1-r4')

    def test_fresh_install_initializes_firewall_but_does_not_start_vpn(self):
        for name in ('ocserv', 'ocserv.running', 'luci-app-ocserv-easy', 'lansyra-backend'):
            (self.root / 'state' / name).unlink()
        self.config.unlink()
        firewall = self.root / 'etc/config/firewall'
        old = firewall.read_bytes()
        self.invoke(ok=False, FAIL_FW4='1')
        self.assertEqual(firewall.read_bytes(), old)
        self.assertFalse((self.root / 'etc/ocserv/easy-install-network').exists())
        self.assertTrue((self.root / 'etc/ocserv/easy-install-pending').exists())
        self.invoke()
        self.assertIn(b'VPN zone fixture', firewall.read_bytes())
        self.assertFalse((self.root / 'etc/ocserv/easy-install-pending').exists())
        self.assertFalse((self.root / 'state/ocserv.running').exists())

    def test_uninstall_preview_and_retry_after_a_failed_apk_removal(self):
        self.put('state/lansyra-backend', '0.18.0-r2\n')
        firewall = self.put('etc/config/firewall', 'admin firewall fixture\nVPN zone fixture\n')
        record = self.root / 'etc/lansyra-uninstall'
        key = self.root / 'etc/ocserv/server-key.pem'
        self.invoke('--dry-run', command='uninstall.sh')
        self.assertTrue((self.root / 'state/ocserv.running').exists())
        self.assertFalse(record.exists())
        self.assertIn(b'VPN zone fixture', firewall.read_bytes())
        self.invoke('--yes', ok=False, command='uninstall.sh', FAIL_DEL='1')
        self.assertTrue(self.config.exists() and key.exists() and (record / 'commit').exists())
        self.assertEqual(firewall.read_bytes(), b'admin firewall fixture\n')
        self.invoke('--yes', command='uninstall.sh')
        self.assertFalse(record.exists() or self.config.exists() or key.exists())
        self.assertTrue(list((self.root / 'root').glob('*/ocserv/server-key.pem')))
        self.invoke('--yes', command='uninstall.sh')


if __name__ == '__main__':
    unittest.main()
