"""Package a synthetic SDK to verify clean staging, revisions and failure preservation."""
import importlib.util
import hashlib
import json
import io
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import tarfile
import unittest
from unittest.mock import patch
import zipfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
from sdk_config import TARGETS
spec = importlib.util.spec_from_file_location("server_package", ROOT / "scripts/package-server.py")
package = importlib.util.module_from_spec(spec)
spec.loader.exec_module(package)


class ServerPackageTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory(prefix="server-package-")
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name) / "project"
        self.sdk = Path(temporary.name) / "sdk"
        for directory in ("server", "docs"):
            shutil.copytree(ROOT / directory, self.root / directory)
        shutil.copyfile(ROOT / ".gitattributes", self.root / ".gitattributes")
        self.sdk.mkdir()
        (self.sdk / "sdk-info.json").write_text(json.dumps({"version": "25.12.5", "target": "armsr/armv8"}))
        (self.sdk / ".config").write_text('CONFIG_USE_APK=y\nCONFIG_TARGET_armsr_armv8=y\nCONFIG_TARGET_ARCH_PACKAGES="aarch64_generic"\n')
        (self.sdk / "feeds.conf").write_text("fixture feeds\n")
        self.write("dl/ocserv-1.6.0.tar.xz", b"synthetic upstream archive")
        recipe = self.root / "server/openwrt/ocserv/Makefile"
        recipe.write_text("PKG_VERSION:=1.6.0\nPKG_RELEASE:=3\nPKG_HASH:=" +
                          package.sha256(self.sdk / "dl/ocserv-1.6.0.tar.xz") + "\n")
        (self.root / "server/openwrt/luci-app-ocserv-easy/Makefile").write_text(
            "PKG_VERSION:=0.4.1\nPKG_RELEASE:=2\n")
        for name in ("ocserv-1.6.0-r3.apk", "luci-app-ocserv-easy-0.4.1-r2.apk"):
            self.write("bin/packages/aarch64/fixture/" + name, b"synthetic APK")
        server_root = self.sdk / "build_dir/target-fixture/ocserv-1.6.0/.pkgdir/ocserv"
        self.binary = server_root / "usr/sbin/ocserv"
        header = bytearray(64)
        header[:6] = b"\x7fELF\x02\x01"
        struct.pack_into("<H", header, 18, 183)
        self.write(self.binary.relative_to(self.sdk), header)
        startup = server_root / "etc/init.d/ocserv"
        startup.parent.mkdir(parents=True)
        shutil.copyfile(self.root / "server/openwrt/ocserv/files/ocserv.init", startup)
        (server_root / "usr/libexec").mkdir(parents=True)
        for name in ('ocserv-render', 'ocserv-access', 'ocserv-certcheck'):
            shutil.copyfile(self.root / "server/openwrt/ocserv/files" / name, server_root / "usr/libexec" / name)
        shutil.copytree(self.root / "server/openwrt/ocserv/files/lua", server_root / "usr/lib/lua/ocserv")
        ui = self.root / "server/openwrt/luci-app-ocserv-easy"
        self.ui_stage = self.sdk / "build_dir/target-fixture/luci-app-ocserv-easy/.pkgdir/luci-app-ocserv-easy"
        shutil.copytree(ui / "root", self.ui_stage)
        shutil.copytree(ui / "luasrc", self.ui_stage / "usr/lib/lua/luci")
        shutil.copytree(ui / "htdocs", self.ui_stage / "www")
        self.runtime = {self.ui_stage / relative for relative in (
            "etc/init.d/ocserv-easy-operation", "usr/libexec/ocserv-easy-operation", "etc/init.d/ocserv-easy-guard", "usr/libexec/ocserv-easy-guard", "usr/libexec/ocserv-account", "usr/sbin/lansyra-uninstall")}
        for path in self.runtime:
            path.chmod(0o755)

    def write(self, relative, data):
        path = self.sdk / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)

    def bundle(self):
        original_output = subprocess.check_output
        original_run = subprocess.run
        def command_output(args, **kwargs):
            if "ls-files" in args:
                return original_output(args, **kwargs)
            return "synthetic audit or revision\n"

        def command(args, **kwargs):
            if "archive" not in args:
                return original_run(args, **kwargs)
            destination = next(arg.removeprefix("--output=") for arg in args if arg.startswith("--output="))
            Path(destination).write_bytes(b"synthetic LuCI source")

        original_stat = Path.stat
        def sdk_stat(path, *args, **kwargs):
            result = original_stat(path, *args, **kwargs)
            # Windows cannot represent the SDK's POSIX executable bits.
            if os.name == "nt" and path in self.runtime:
                values = list(result)
                values[0] |= 0o111
                return os.stat_result(values)
            return result

        with patch.object(package, "ROOT", self.root), patch.object(sys, "argv", ["package-server", str(self.sdk)]), \
                patch.dict(os.environ, RELEASE_VERSION="1.6.0", BUILD_TIMESTAMP="2026-09-29T01:02:03Z"), \
                patch.object(package.subprocess, "check_output", side_effect=command_output), \
                patch.object(package.subprocess, "run", side_effect=command), patch.object(Path, "stat", sdk_stat):
            package.main()
        return next((self.root / "dist").glob("*.zip"))

    def native_candidate(self):
        name = "lansyra-native-check"
        self.write(f"bin/packages/aarch64/fixture/{name}-0.18.0-r1.apk", b"synthetic native APK")
        self.write(f"build_dir/target-fixture/{name}-0.18.0/.pkgdir/{name}/usr/libexec/{name}", self.binary.read_bytes() + b"unstripped")
        path = Path(f"native-apk-fixture/usr/libexec/{name}")
        self.write(path, self.binary.read_bytes())
        self.write(f"native-apk-fixture/lib/apk/packages/{name}.list", f"/usr/libexec/{name}\n".encode("ascii"))
        (self.root / "LICENSE").write_text("fixture license\n", encoding="ascii")
        binary = self.sdk / path
        binary.chmod(0o755)
        return binary

    def native_bundle(self, binary, *libraries):
        original_stat = Path.stat
        extracted = None

        def apk_extract(argv, **kwargs):
            nonlocal extracted
            self.assertEqual(argv[:4], [str(self.sdk / "staging_dir/host/bin/apk"), "extract", "--allow-untrusted", "--destination"])
            self.assertEqual(Path(argv[5]).name, "lansyra-native-check-0.18.0-r1.apk")
            self.assertTrue(kwargs["check"])
            root = Path(argv[4])
            shutil.copytree(binary.parents[2], root, dirs_exist_ok=True)
            extracted = root / "usr/libexec/lansyra-native-check"

        def sdk_stat(path, *args, **kwargs):
            result = original_stat(path, *args, **kwargs)
            if os.name == "nt" and path == extracted:
                values = list(result)
                values[0] |= 0o111
                return os.stat_result(values)
            return result

        dynamic = "\n".join(f"(NEEDED) Shared library: [lib{library}.so.1]" for library in libraries)
        with patch.object(package, "ROOT", self.root), patch.object(sys, "argv", ["package-server", str(self.sdk), "--native-check"]), \
                patch.object(package.subprocess, "run", side_effect=apk_extract), \
                patch.object(package.subprocess, "check_output", return_value=dynamic) as readelf, patch.object(Path, "stat", sdk_stat):
            package.main()
            self.assertEqual(Path(readelf.call_args.args[0][2]), extracted)
        return self.root / "dist/native-check/aarch64_generic"

    def test_native_check_is_an_independent_read_only_artifact(self):
        binary = self.native_candidate()
        output = self.native_bundle(binary, "uci", "json-c", "gnutls")
        self.assertFalse(list((self.root / "dist").glob("*.zip")))
        info = json.loads((output / "BUILDINFO.json").read_text(encoding="utf-8"))
        self.assertEqual(info["mode"], "read-only-native-check")
        self.assertEqual(info["binary_bytes"], binary.stat().st_size)
        self.assertEqual(info["binary_sha256"], package.sha256(binary))
        for line in (output / "SHA256SUMS").read_text().splitlines():
            digest, name = line.split("  ", 1)
            self.assertEqual(digest, package.sha256(output / name))
        with tarfile.open(output / "native-check-source.tar.gz") as sources:
            self.assertIn("server/native/check_main.c", sources.getnames())
            self.assertIn("server/openwrt/lansyra-native-check/Makefile", sources.getnames())
            self.assertIn("LICENSE", sources.getnames())
            self.assertNotIn("server/tools/install.sh", sources.getnames())

    def test_native_check_rejects_extra_files_wrong_abi_and_lua(self):
        binary = self.native_candidate()
        with self.assertRaisesRegex(RuntimeError, "must not load a Lua"):
            self.native_bundle(binary, "uci", "json-c", "gnutls", "lua")
        header = bytearray(binary.read_bytes())
        header[4] = 1
        binary.write_bytes(header)
        with self.assertRaisesRegex(RuntimeError, "ELF does not match"):
            self.native_bundle(binary, "uci", "json-c", "gnutls")
        binary.write_bytes(self.binary.read_bytes())
        (binary.parents[2] / "etc").mkdir()
        with self.assertRaisesRegex(RuntimeError, "only its executable"):
            self.native_bundle(binary, "uci", "json-c", "gnutls")

    def test_native_check_accepts_only_the_openwrt_index_for_its_own_binary(self):
        binary = self.native_candidate()
        fixture = binary.parents[2]
        index = fixture / "lib/apk/packages/lansyra-native-check.list"
        original = index.read_bytes()
        index.write_bytes(original + b"/etc/init.d/native-check\n")
        with self.assertRaisesRegex(RuntimeError, "unexpected OpenWrt package index"):
            self.native_bundle(binary, "uci", "json-c", "gnutls")
        index.write_bytes(original)
        (index.parent / "another-package.list").write_bytes(original)
        with self.assertRaisesRegex(RuntimeError, "only its executable"):
            self.native_bundle(binary, "uci", "json-c", "gnutls")

    def test_package_includes_revisions_metadata_and_verified_file_list(self):
        archive = self.bundle()
        self.assertIn("ocserv-1.6.0-r3-openwrt-", archive.name)
        self.assertIn("ui-0.4.1-r2-1.6.0", archive.name)
        with zipfile.ZipFile(archive) as contents:
            prefix = archive.stem + "/"
            info = json.loads(contents.read(prefix + "BUILDINFO.json"))
            self.assertEqual(info["build_timestamp"], "2026-09-29T01:02:03Z")
            self.assertEqual(info["management_ui_release"], "2")
            self.assertEqual(contents.read(prefix + "with-lock.lua"), (self.root / "server/openwrt/luci-app-ocserv-easy/root/usr/share/ocserv-easy/with-lock.lua").read_bytes())
            self.assertEqual(contents.read(prefix + "lease.lua"),
                             (self.root / "server/openwrt/luci-app-ocserv-easy/luasrc/model/ocserv_easy/lease.lua").read_bytes())
            self.assertEqual(contents.read(prefix + "uninstall.sh"),
                             (self.ui_stage / "usr/sbin/lansyra-uninstall").read_bytes())
            for guide in ("CONNECTION-PROFILE.md", "ROUTER-TESTING.md"):
                self.assertEqual(contents.read(prefix + guide), (self.root / "docs" / guide).read_bytes())
            for name in ('run.lua', 'network.lua'):
                self.assertEqual(contents.read(prefix + name), (self.ui_stage / 'usr/share/ocserv-easy' / name).read_bytes())
            self.assertEqual(contents.read(prefix + 'offloading.lua'),
                             (self.root / 'server/openwrt/ocserv/files/lua/offloading.lua').read_bytes())
            self.assertEqual(contents.read(prefix + 'process.lua'),
                             (self.root / 'server/openwrt/ocserv/files/lua/process.lua').read_bytes())
            self.assertEqual(contents.read(prefix + 'firewall.lua'),
                             (self.ui_stage / 'usr/lib/lua/luci/model/ocserv_easy/firewall.lua').read_bytes())
            self.assertIn(prefix + "UNINSTALL.md", contents.namelist())
            self.assertFalse(any("/validation/" in name or name.endswith("ocserv-elf-dependencies.txt")
                                 for name in contents.namelist()))
            self.assertEqual(contents.getinfo(prefix + "source/ocserv-1.6.0.tar.xz").compress_type, zipfile.ZIP_STORED)
            for line in contents.read(prefix + "SHA256SUMS").decode().splitlines():
                checksum, filename = line.split("  ", 1)
                self.assertEqual(hashlib.sha256(contents.read(prefix + filename)).hexdigest(), checksum)
        audit = self.root / "test-results/package-openwrt-aarch64_generic"
        self.assertTrue((audit / "ocserv-elf-dependencies.txt").is_file())
        hashes = json.loads((audit / "ui-assets.json").read_text())
        for filename, checksum in hashes.items():
            self.assertEqual(checksum, package.sha256(self.ui_stage / "www/luci-static/resources/ocserv-easy" / filename))

    def test_recipe_source_excludes_untracked_backups_and_old_builds(self):
        subprocess.run(["git", "init", "-q", str(self.root)], check=True)
        subprocess.run(["git", "-C", str(self.root), "add", "server/openwrt"], check=True)
        private = self.root / "server/openwrt/ocserv/private.key"
        private.write_text("synthetic untracked backup")
        archive = self.bundle()
        with zipfile.ZipFile(archive) as contents:
            with tarfile.open(fileobj=io.BytesIO(contents.read(archive.stem + "/source/openwrt-recipes.tar.gz"))) as recipes:
                self.assertIn("openwrt/ocserv/Makefile", recipes.getnames())
                for module in ("configuration.lua", "query_cache.lua", "lease.lua", "proxy.lua", "guard_state.lua", "occtl.lua", "json_array.lua"):
                    self.assertIn("openwrt/luci-app-ocserv-easy/luasrc/model/ocserv_easy/" + module, recipes.getnames())
                for module in ("logic.lua", "storage.lua", "process.lua", "runtime.lua", "proxy_registry.lua", "proxy_template.lua", "access.lua", "access_proxy.lua", "access_openclash.lua", "access_ucode.lua", "access_routes.lua", "access_sessions.lua", "access_runtime.lua"):
                    self.assertIn("openwrt/ocserv/files/lua/" + module, recipes.getnames())
                self.assertNotIn("openwrt/ocserv/private.key", recipes.getnames())

    def test_existing_unpacked_output_cannot_contaminate_next_bundle(self):
        archive = self.bundle()
        stale = archive.with_suffix("")
        stale.mkdir()
        (stale / "obsolete.apk").write_bytes(b"stale")
        (stale / "private.key").write_bytes(b"synthetic private data")
        self.bundle()
        with zipfile.ZipFile(archive) as contents:
            self.assertFalse(any(name.endswith(("obsolete.apk", "private.key")) for name in contents.namelist()))

    def test_failed_elf_audit_preserves_previous_bundle_and_cleans_staging(self):
        archive = self.bundle()
        checksum = package.sha256(archive)
        self.binary.write_bytes(b"invalid executable")
        with self.assertRaisesRegex(RuntimeError, "ELF"):
            self.bundle()
        self.assertEqual(package.sha256(archive), checksum)
        self.assertEqual(list((self.root / "dist").glob("server-*")), [])

    def test_failed_source_verification_preserves_previous_bundle(self):
        archive = self.bundle()
        checksum = package.sha256(archive)
        (self.sdk / "dl/ocserv-1.6.0.tar.xz").write_bytes(b"corrupt")
        with self.assertRaisesRegex(RuntimeError, "source checksum"):
            self.bundle()
        self.assertEqual(package.sha256(archive), checksum)

    def test_stale_maintenance_lease_rejects_the_bundle(self):
        archive = self.bundle()
        checksum = package.sha256(archive)
        (self.ui_stage / "usr/lib/lua/luci/model/ocserv_easy/lease.lua").write_text("return {}\n")
        with self.assertRaisesRegex(RuntimeError, "Stale management module: lease.lua"):
            self.bundle()
        self.assertEqual(package.sha256(archive), checksum)

    def test_stale_uninstaller_and_maintenance_page_reject_the_bundle(self):
        for relative, source in (
            ('usr/sbin/lansyra-uninstall', 'root/usr/sbin/lansyra-uninstall'),
            ('usr/share/ocserv-easy/with-lock.lua', 'root/usr/share/ocserv-easy/with-lock.lua'),
            ('usr/share/ocserv-easy/run.lua', 'root/usr/share/ocserv-easy/run.lua'),
            ('usr/share/ocserv-easy/network.lua', 'root/usr/share/ocserv-easy/network.lua'),
            ('www/luci-static/resources/ocserv-easy/maintenance.js',
             'htdocs/luci-static/resources/ocserv-easy/maintenance.js'),
        ):
            with self.subTest(relative=relative):
                path = self.ui_stage / relative
                path.write_text('stale fixture')
                with self.assertRaisesRegex(RuntimeError, 'Stale'):
                    self.bundle()
                shutil.copyfile(self.root / 'server/openwrt/luci-app-ocserv-easy' / source, path)

    def test_stale_recovery_schema_rejects_the_bundle(self):
        archive = self.bundle()
        checksum = package.sha256(archive)
        (self.ui_stage / "usr/lib/lua/luci/model/ocserv_easy/guard_state.lua").write_text("return {}\n")
        with self.assertRaisesRegex(RuntimeError, "Stale management module: guard_state.lua"):
            self.bundle()
        self.assertEqual(package.sha256(archive), checksum)

    def test_stale_session_parser_rejects_the_bundle(self):
        archive = self.bundle()
        checksum = package.sha256(archive)
        (self.ui_stage / "usr/lib/lua/luci/model/ocserv_easy/occtl.lua").write_text("return {}\n")
        with self.assertRaisesRegex(RuntimeError, "Stale management module: occtl.lua"):
            self.bundle()
        self.assertEqual(package.sha256(archive), checksum)

    def test_stale_stream_framer_rejects_the_bundle(self):
        archive = self.bundle()
        checksum = package.sha256(archive)
        (self.ui_stage / "usr/lib/lua/luci/model/ocserv_easy/json_array.lua").write_text("return {}\n")
        with self.assertRaisesRegex(RuntimeError, "Stale management module: json_array.lua"):
            self.bundle()
        self.assertEqual(package.sha256(archive), checksum)

    def test_stale_or_missing_table_asset_rejects_the_bundle(self):
        archive = self.bundle()
        checksum = package.sha256(archive)
        asset = self.ui_stage / "www/luci-static/resources/ocserv-easy/table.js"
        asset.write_text("/* stale asset */\n")
        with self.assertRaisesRegex(RuntimeError, "Stale or modified management asset: table.js"):
            self.bundle()
        asset.unlink()
        with self.assertRaisesRegex(RuntimeError, "Cannot locate.*table.js"):
            self.bundle()
        self.assertEqual(package.sha256(archive), checksum)

    def test_all_targets_package_and_reject_wrong_elf(self):
        for target, config in TARGETS.items():
            with self.subTest(target=target):
                (self.sdk / "sdk-info.json").write_text(json.dumps({"version": "25.12.5", "target": target}))
                (self.sdk / ".config").write_text('CONFIG_USE_APK=y\nCONFIG_TARGET_' + target.replace('/', '_') +
                    '=y\nCONFIG_TARGET_ARCH_PACKAGES="' + config['architecture'] + '"\n')
                header = bytearray(64)
                header[:6] = b'\x7fELF' + bytes([config['elf_class'], config['elf_data']])
                struct.pack_into('<H' if config['elf_data'] == 1 else '>H', header, 18, config['elf_machine'])
                self.binary.write_bytes(header)
                self.bundle()
                archives = list((self.root / 'dist').glob('*-' + config['architecture'] + '-*.zip'))
                self.assertEqual(len(archives), 1)
                with zipfile.ZipFile(archives[0]) as contents:
                    prefix = archives[0].stem + '/'
                    self.assertEqual(contents.read(prefix + 'APK-ARCHITECTURES').decode().splitlines(), config['apk_architectures'])
                    self.assertEqual(json.loads(contents.read(prefix + 'BUILDINFO.json'))['architecture'], config['architecture'])
                header[4] = 3 - config['elf_class']
                self.binary.write_bytes(header)
                with self.assertRaisesRegex(RuntimeError, 'ELF'):
                    self.bundle()
        self.assertEqual(len(list((self.root / 'dist').glob('SHA256SUMS-openwrt-*.txt'))), len(TARGETS))

    def test_wrong_sdk_target_rejected(self):
        (self.sdk / '.config').write_text('CONFIG_USE_APK=y\nCONFIG_TARGET_x86_64=y\nCONFIG_TARGET_ARCH_PACKAGES="x86_64"\n')
        with self.assertRaisesRegex(RuntimeError, 'SDK target'):
            self.bundle()


if __name__ == "__main__":
    unittest.main()
