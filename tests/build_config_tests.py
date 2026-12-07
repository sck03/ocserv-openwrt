"""Check upstream overrides and SDK selection without downloads or changing the checkout."""
import importlib.util
from pathlib import Path
import sys
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
from sdk_config import BASE, TARGETS, resolve_sdk

spec = importlib.util.spec_from_file_location("prepare_build", ROOT / "scripts/prepare-build.py")
prepare = importlib.util.module_from_spec(spec)
spec.loader.exec_module(prepare)


class BuildSelectionTests(unittest.TestCase):
    def test_default_source_keeps_known_checksum(self):
        with patch.object(prepare, "official_checksum", side_effect=AssertionError("Unexpected download")):
            self.assertEqual(prepare.selected("1.6.1", "a" * 64, "", "", (1, 6, 1), "server"), ("1.6.1", "a" * 64))

    def test_new_source_resolves_official_checksum_once(self):
        for component, current, version, minimum in (("server", "1.6.1", "1.6.2", (1, 6, 1)), ("client", "9.21", "9.22", (9, 21, 0))):
            with self.subTest(component=component), patch.object(prepare, "official_checksum", return_value="b" * 64) as resolve:
                self.assertEqual(prepare.selected(current, "a" * 64, version, "", minimum, component), (version, "b" * 64))
                resolve.assert_called_once_with(component, version)

    def test_new_source_and_checksum(self):
        with patch.object(prepare, "official_checksum", side_effect=AssertionError("Unexpected download")):
            self.assertEqual(prepare.selected("9.21", "a" * 64, "9.22", "B" * 64, (9, 21, 0), "client"), ("9.22", "b" * 64))

    def test_source_rejects_unsafe_version_and_old_api(self):
        for version in ("1.5.0", "1.6.0", "../1.6.1", "1.6.1;id", "1.6", "1.6.1-rc1", "1." + "0" * 33 + ".0"):
            with self.assertRaises(ValueError):
                prepare.selected("1.6.1", "a" * 64, version, "b" * 64, (1, 6, 1), "server")

    def test_archives_require_successful_signature_from_pinned_primary_key(self):
        from subprocess import CompletedProcess
        from hashlib import sha256
        for component, version, fingerprint, suffix in (
                ("server", "1.6.1", prepare.OCSERV_SIGNER, ".sig"),
                ("client", "9.22", prepare.OPENCONNECT_SIGNER, ".asc")):
            status = f"[GNUPG:] VALIDSIG {'A' * 40} 2026-01-01 1 0 4 0 1 8 00 {fingerprint}\n"
            for code, body, valid in ((0, status, True), (1, status, False),
                    (0, status.replace(fingerprint, "B" * 40), False), (0, "", False),
                    (0, status * 2, False), (0, "[GNUPG:] VALIDSIG ", False)):
                with self.subTest(component=component, code=code, body=body), \
                        patch.object(prepare.shutil, "which", return_value="gpg"), \
                        patch.object(prepare, "fetch", return_value=b"fixture") as fetch, \
                        patch.object(prepare.subprocess, "run", side_effect=[CompletedProcess([], 0), CompletedProcess([], code, body)]):
                    if valid:
                        self.assertEqual(prepare.official_checksum(component, version), sha256(b"fixture").hexdigest())
                        urls = [call.args[0] for call in fetch.call_args_list]
                        self.assertEqual(urls[1], urls[0] + suffix)
                        self.assertIn(version, urls[0])
                    else:
                        with self.assertRaisesRegex(ValueError, "signature"):
                            prepare.official_checksum(component, version)

    def test_wrong_series_and_paths_are_rejected(self):
        for version in ("24.10.8", "26.01.1", "../25.12.5", "25.12-SNAPSHOT", "25.12.0-rc1", "25.11.9"):
            with self.assertRaises(ValueError):
                resolve_sdk(version, fetch=lambda _: self.fail("Invalid version should not fetch"))

    def test_auto_uses_numeric_stable_version_and_exact_hash(self):
        name = "openwrt-sdk-25.12.10-armsr-armv8_gcc-14.3.0_musl.Linux-x86_64.tar.zst"
        base = BASE + "25.12.10/targets/armsr/armv8/"
        pages = {BASE: '<a href="25.12.9/"><a href="25.12.10/"><a href="26.01.1/"><a href="25.12.11-rc1/">',
                 base: f'<a href="{name}">', base + "sha256sums": "c" * 64 + " *" + name + "\n"}
        for requested in ("auto", "", "  "):
            with self.subTest(requested=requested):
                entry = resolve_sdk(requested, fetch=pages.__getitem__)
                self.assertEqual(entry["version"], "25.12.10")
                self.assertEqual(entry["sha256"], "c" * 64)
                self.assertEqual(entry["checksum_origin"], base + "sha256sums")

    def test_auto_rejects_index_without_stable_releases(self):
        with self.assertRaisesRegex(ValueError, "No released"):
            resolve_sdk(fetch=lambda _: '<a href="25.12.11-rc1/"><a href="snapshots/">')

    def test_explicit_sdk_does_not_query_release_index(self):
        name = "openwrt-sdk-25.12.5-armsr-armv8_gcc-14.3.0_musl.Linux-x86_64.tar.zst"
        base = BASE + "25.12.5/targets/armsr/armv8/"
        pages = {base: f'<a href="{name}">', base + "sha256sums": "a" * 64 + "  " + name}
        entry = resolve_sdk("25.12.5", fetch=pages.__getitem__)
        self.assertEqual(entry["version"], "25.12.5")
        self.assertEqual(entry["sha256"], "a" * 64)

    def test_missing_sdk_checksum_fails(self):
        name = "openwrt-sdk-25.12.6-armsr-armv8_gcc-14.3.0_musl.Linux-x86_64.tar.zst"
        with self.assertRaisesRegex(ValueError, "SHA256SUMS"):
            resolve_sdk("25.12.6", fetch=lambda url: "" if url.endswith("sha256sums") else f'<a href="{name}">')

    def test_all_target_urls_and_metadata(self):
        for target, config in TARGETS.items():
            with self.subTest(target=target):
                name = 'openwrt-sdk-25.12.6-' + target.replace('/', '-') + '_gcc-14.3.0_musl.Linux-x86_64.tar.zst'
                base = BASE + '25.12.6/targets/' + target + '/'
                pages = {base: f'<a href="{name}">', base + 'sha256sums': 'd' * 64 + '  ' + name}
                entry = resolve_sdk('25.12.6', fetch=pages.__getitem__, target=target)
                self.assertEqual(entry['url'], base + name)
                self.assertEqual(entry['architecture'], config['architecture'])
                self.assertEqual(entry['target'], target)

    def test_unsupported_target_fails_before_download(self):
        for target in ('../x86/64', 'x86/invalid', 'unknown'):
            with self.assertRaises(ValueError):
                resolve_sdk(target=target, fetch=lambda _: self.fail('unexpected download'))


if __name__ == "__main__":
    unittest.main()
