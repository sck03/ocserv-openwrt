#!/usr/bin/env python3
"""Portable regressions for mobile source integrity and iOS signing validation."""
import copy
import datetime
import hashlib
import importlib.util
import io
import json
from pathlib import Path
import shutil
import tarfile
import tempfile
import struct
import subprocess
import sys
import unittest
import zipfile
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
import build_common


def module(name):
    spec = importlib.util.spec_from_file_location(name, ROOT / "scripts" / (name + ".py"))
    result = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(result)
    return result


sources = module("mobile-sources")
signing = module("ios-signing")
android_audit = module("audit-android")
android_prepare = module("prepare-mobile-android")
packaging = module("package-mobile")


class AndroidTests(unittest.TestCase):
    def elf(self, bits=2, machine=183, alignment=16384):
        data = bytearray(128)
        data[:6] = b"\x7fELF" + bytes([bits, 1])
        struct.pack_into("<H", data, 18, machine)
        if bits == 2:
            struct.pack_into("<Q", data, 32, 64)
            struct.pack_into("<HH", data, 54, 56, 1)
            struct.pack_into("<I", data, 64, 1)
            struct.pack_into("<Q", data, 112, alignment)
        else:
            struct.pack_into("<I", data, 28, 64)
            struct.pack_into("<HH", data, 42, 32, 1)
            struct.pack_into("<I", data, 64, 1)
            struct.pack_into("<I", data, 92, alignment)
        return data

    def test_accepts_three_aligned_architectures(self):
        for abi, (bits, machine) in android_audit.MACHINES.items():
            android_audit.audit_elf(self.elf(bits, machine), abi)

    def test_rejects_wrong_architecture_and_old_page_alignment(self):
        for data in (self.elf(alignment=4096), self.elf(machine=62), self.elf()[:70], b"not an ELF"):
            with self.assertRaises(ValueError):
                android_audit.audit_elf(data, "arm64-v8a")

    def test_adaptations_fail_on_ambiguous_upstream(self):
        with self.assertRaises(ValueError):
            android_prepare.once("old old", "old", "new")
        with self.assertRaises(ValueError):
            __import__("source_edits").section("end before start", "start", "end", "new")

    def test_apk_identity_checks_every_localized_name(self):
        badging = "package: name='io.github.sck03.lansyra' versionCode='20'\napplication-label:'岚序 Lansyra'\n"
        android_audit.audit_badging(badging + "application-label-zh-CN:'岚序 Lansyra'\n")
        for invalid in ("", badging.replace("sck03.lansyra", "sck03.other"),
                        badging + "application-label-en:'Legacy Client'\n"):
            with self.subTest(invalid=invalid), self.assertRaises(ValueError):
                android_audit.audit_badging(invalid)


class SourceTests(unittest.TestCase):
    @unittest.skipUnless((ROOT / "scripts/sources.json").is_file(), "Windows manifest is outside the mobile source bundle")
    def test_shared_native_archives_have_the_same_checksum(self):
        mobile = json.loads((ROOT / "mobile/sources.json").read_text())
        windows = json.loads((ROOT / "scripts/sources.json").read_text())
        for component in ("openconnect", "libxml2"):
            entry = mobile[component]
            self.assertEqual(entry["sha256"], windows[entry["filename"]]["sha256"])

    def test_source_cli_follows_manifest_updates(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / "scripts").mkdir()
            (root / "mobile").mkdir()
            for name in ("build_common.py", "source-directory.py"):
                shutil.copyfile(ROOT / "scripts" / name, root / "scripts" / name)
            for version in ("3.5.9", "4.1.0"):
                pinned = "openssl-" + version
                (root / "mobile/sources.json").write_text(json.dumps({
                    "openssl": {"directory": pinned, "filename": pinned + ".tar.gz"}
                }))
                for args, expected in (([], pinned), (["--version"], version)):
                    output = subprocess.check_output([
                        sys.executable, root / "scripts/source-directory.py", "openssl", "--mobile", *args
                    ], text=True)
                    self.assertEqual(output.strip(), expected)

    def test_mobile_build_rejects_unverified_or_escaping_source_selection(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / "mobile").mkdir()
            for selected, archive in (("openssl-3.5.9", "openssl-3.5.8.tar.gz"),
                                      ("../openssl-3.5.9", "../openssl-3.5.9.tar.gz"),
                                      ("openssl-3.5.9;id", "openssl-3.5.9;id.tar.gz")):
                (root / "mobile/sources.json").write_text(json.dumps({
                    "openssl": {"directory": selected, "filename": archive}
                }))
                with self.subTest(selected=selected), patch.object(build_common, "ROOT", root), \
                        self.assertRaises(ValueError):
                    build_common.source_directory("openssl", mobile=True)

    def test_android_compile_preparation_excludes_native_downloads(self):
        entries = json.loads((ROOT / "mobile/sources.json").read_text())
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            def unpack(_archive, destination, name):
                (destination / name).mkdir()
            with patch.object(sources, "ROOT", root), patch.object(sources, "fetch") as fetch, \
                    patch.object(sources, "unpack", side_effect=unpack), \
                    patch.object(sources.importlib.util, "module_from_spec", return_value=android_prepare), \
                    patch.object(sources.importlib.util, "spec_from_file_location"), \
                    patch.object(android_prepare, "prepare") as prepare:
                sources.prepare("android", app_only=True)
                fetch.assert_called_once_with(entries["opentunnel"], root / ".tools/mobile-downloads")
                prepare.assert_called_once_with(root / "build/mobile/android/app", root)
                info = json.loads((root / "build/mobile/android/BUILDINFO.json").read_text())
                self.assertEqual(set(info), {"opentunnel"})
        with self.assertRaises(ValueError):
            sources.prepare("ios", app_only=True)

    def test_manifest_has_fixed_https_sources(self):
        manifest = json.loads((ROOT / "mobile/sources.json").read_text())
        for entry in manifest.values():
            self.assertTrue(entry["url"].startswith("https://"))
            self.assertRegex(entry["sha256"], r"^[0-9a-f]{64}$")
            self.assertNotIn("/latest/", entry["url"])
        self.assertIn("0535533dfb7d3a656bfdb880d51f731c109135c1", manifest["opentunnel"]["url"])

    def test_download_verifies_before_installing(self):
        with tempfile.TemporaryDirectory() as directory:
            destination = Path(directory)
            entry = {"filename": "source.tar.gz", "url": "https://example.invalid/source",
                     "sha256": hashlib.sha256(b"expected").hexdigest()}
            with patch.object(build_common.urllib.request, "urlopen", return_value=io.BytesIO(b"corrupt")):
                with self.assertRaises(RuntimeError):
                    sources.fetch(entry, destination)
            self.assertFalse((destination / entry["filename"]).exists())
            self.assertEqual(list(destination.iterdir()), [])
            with patch.object(build_common.urllib.request, "urlopen", return_value=io.BytesIO(b"expected")):
                archive = sources.fetch(entry, destination)
            archive.write_bytes(b"tampered")
            with self.assertRaises(RuntimeError):
                sources.fetch(entry, destination)

    def test_download_retries_and_cleans_failed_attempts(self):
        with tempfile.TemporaryDirectory() as directory:
            archive = Path(directory) / "source.tar.gz"
            checksum = hashlib.sha256(b"expected").hexdigest()
            with patch.object(build_common.time, "sleep"), patch.object(
                build_common.urllib.request, "urlopen",
                side_effect=[OSError("offline"), io.BytesIO(b"expected")],
            ) as request:
                build_common.download_verified(archive, "https://example.invalid", checksum)
                self.assertEqual(request.call_count, 2)
            with patch.object(build_common.urllib.request, "urlopen") as request:
                build_common.download_verified(archive, "https://example.invalid", checksum)
                request.assert_not_called()
            archive.unlink()
            with patch.object(build_common.time, "sleep"), patch.object(
                build_common.urllib.request, "urlopen", side_effect=OSError("offline"),
            ) as request:
                with self.assertRaises(OSError):
                    build_common.download_verified(archive, "https://example.invalid", checksum)
                self.assertEqual(request.call_count, 3)
            self.assertEqual(list(Path(directory).iterdir()), [])

    def test_concurrent_downloads_use_independent_temporary_files(self):
        with tempfile.TemporaryDirectory() as directory:
            archive = Path(directory) / "source.tar.gz"
            checksum = hashlib.sha256(b"expected").hexdigest()

            class InterleavedResponse(io.BytesIO):
                def read(self, size=-1):
                    if self.tell() == 0:
                        build_common.download_verified(archive, "https://example.invalid", checksum)
                    return super().read(size)

            with patch.object(build_common.urllib.request, "urlopen", side_effect=[
                InterleavedResponse(b"expected"), io.BytesIO(b"expected"),
            ]):
                build_common.download_verified(archive, "https://example.invalid", checksum)
            self.assertEqual(archive.read_bytes(), b"expected")
            # MSYS Python can preserve a mixed separator returned by iterdir;
            # compare filesystem identity instead of the lexical Path spelling.
            remaining = list(Path(directory).iterdir())
            self.assertEqual(len(remaining), 1)
            self.assertTrue(remaining[0].samefile(archive))

    def test_download_rejects_unsafe_archive_names(self):
        for name in ("../source.tar.gz", "..\\source.tar.gz", ".", "", "/source.tar.gz"):
            with self.subTest(name=name), patch.object(sources, "download_verified") as download:
                with self.assertRaises(ValueError):
                    sources.fetch({"filename": name}, Path("unused"))
                download.assert_not_called()

    def test_archive_rejects_path_escape(self):
        for name in ("../escape", "source/../../escape"):
            with self.subTest(name=name), tempfile.TemporaryDirectory() as directory:
                archive = Path(directory) / "source.tar"
                with tarfile.open(archive, "w") as tar:
                    item = tarfile.TarInfo(name)
                    item.size = 3
                    tar.addfile(item, io.BytesIO(b"bad"))
                with self.assertRaises((ValueError, tarfile.FilterError)):
                    sources.unpack(archive, Path(directory) / "out", "source")
                self.assertFalse((Path(directory) / "escape").exists())


class PackagingTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name).resolve()
        self.out = self.root / "dist/ios"
        self.out.mkdir(parents=True)
        self.source_out = self.root / "dist/ios-source"
        self.source_package = self.source_out / "Lansyra-ios-source.zip"
        self.archive = self.root / ".tools/mobile-downloads/source.tar.gz"
        self.archive.parent.mkdir(parents=True)
        self.archive.write_bytes(b"upstream archive")
        self.entries = {"core": {"filename": self.archive.name, "sha256": build_common.sha256(self.archive)}}
        self.info = self.root / "build/mobile/ios/BUILDINFO.json"
        self.info.parent.mkdir(parents=True)
        self.info.write_text(json.dumps(self.entries))
        (self.root / "mobile/ios").mkdir(parents=True)
        (self.root / "mobile/ios/app.swift").write_text("tracked source")
        subprocess.run(["git", "init", "-q", str(self.root)], check=True)
        subprocess.run(["git", "-C", str(self.root), "add", "mobile/ios/app.swift"], check=True)
        self.root_patch = patch.object(packaging, "ROOT", self.root)
        self.root_patch.start()
        self.addCleanup(self.root_patch.stop)

    def test_only_tracked_current_sources_and_uncompressed_upstream(self):
        (self.root / "mobile/ios/app.swift").write_text("current changes")
        (self.root / "mobile/ios/backup.txt").write_text("private backup")
        packaging.package("ios")
        with zipfile.ZipFile(self.source_package) as bundle:
            self.assertEqual(set(bundle.namelist()), {"project/mobile/ios/app.swift", "upstream/source.tar.gz"})
            self.assertEqual(bundle.read("project/mobile/ios/app.swift"), b"current changes")
            self.assertEqual(bundle.getinfo("upstream/source.tar.gz").compress_type, zipfile.ZIP_STORED)
        checksum = build_common.sha256(self.source_package)
        self.assertIn(checksum, (self.source_out / "SHA256SUMS.txt").read_text())
        self.assertNotIn(checksum, (self.out / "SHA256SUMS.txt").read_text())

    def test_failed_package_preserves_previous_outputs(self):
        packaging.package("ios")
        def outputs():
            return {p.relative_to(self.root / "dist"): p.read_bytes()
                    for p in (self.root / "dist").rglob("*") if p.is_file()}
        previous = outputs()
        self.archive.write_bytes(b"corrupt")
        with self.assertRaises(ValueError):
            packaging.package("ios")
        self.assertEqual(outputs(), previous)

    def test_macos_includes_icon_and_shared_core_without_other_apps(self):
        for name in ("resources/app.ico", "client/apple/PacketTunnelProvider.m", "desktop/macos/App/main.swift", "desktop/linux/main.cpp"):
            path = self.root / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text("fixture source")
            subprocess.run(["git", "-C", str(self.root), "add", name], check=True)
        info = self.root / "build/desktop/macos/BUILDINFO.json"
        info.parent.mkdir(parents=True)
        info.write_text(json.dumps(self.entries))
        packaging.package("macos")
        with zipfile.ZipFile(self.root / "dist/macos-source/Lansyra-macos-source.zip") as bundle:
            names = set(bundle.namelist())
        self.assertIn("project/resources/app.ico", names)
        self.assertIn("project/client/apple/PacketTunnelProvider.m", names)
        self.assertIn("project/desktop/macos/App/main.swift", names)
        self.assertNotIn("project/desktop/linux/main.cpp", names)
        self.assertNotIn("project/mobile/ios/app.swift", names)

    def test_runtime_checksums_exclude_test_reports_and_source_archives(self):
        for name in ("Lansyra-ios.ipa", "BUILDINFO.json", "validation.log", "corresponding-source.zip"):
            (self.out / name).write_bytes(b"fixture output")
        packaging.package("ios")
        names = {line.split("  ", 1)[1] for line in (self.out / "SHA256SUMS.txt").read_text().splitlines()}
        self.assertEqual(names, {"Lansyra-ios.ipa", "BUILDINFO.json"})
        self.assertTrue(self.source_package.is_file())

    def test_source_keeps_mobile_build_inputs_without_unrelated_scripts(self):
        retained = ("scripts/build-ios.sh", "scripts/build-apple-core.sh", "scripts/mobile-sources.py",
                    "scripts/build_common.py", "scripts/source-directory.py", "scripts/ios-signing.py", "scripts/package-mobile.py",
                    "scripts/prepare-mobile-android.py", "scripts/audit-android.py")
        unrelated = ("scripts/build.ps1", "scripts/package-server.py", "scripts/build-linux.sh",
                     ".github/workflows/build-client.yml", ".github/workflows/build-server.yml")
        for name in (*retained, *unrelated):
            path = self.root / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text("fixture build input")
            subprocess.run(["git", "-C", str(self.root), "add", name], check=True)
        packaging.package("ios")
        with zipfile.ZipFile(self.source_package) as bundle:
            names = set(bundle.namelist())
            for name in retained:
                self.assertIn("project/" + name, names)
            for name in unrelated:
                self.assertNotIn("project/" + name, names)

    def test_rejects_escaping_archive_name(self):
        self.entries["core"]["filename"] = "../source.tar.gz"
        self.info.write_text(json.dumps(self.entries))
        with self.assertRaisesRegex(ValueError, "Invalid source archive name"):
            packaging.package("ios")
        self.assertEqual(list(self.out.iterdir()), [])


class SigningTests(unittest.TestCase):
    def setUp(self):
        self.profile = {
            "ApplicationIdentifierPrefix": ["PREFIX1234"], "TeamIdentifier": ["TEAM123456"],
            "ExpirationDate": datetime.datetime.now() + datetime.timedelta(days=30),
            "UUID": "01234567-89AB-CDEF-0123-456789ABCDEF", "ProvisionedDevices": ["device"],
            "Entitlements": {"application-identifier": "PREFIX1234.io.github.sck03.lansyra",
                             "com.apple.developer.networking.networkextension": ["packet-tunnel-provider"],
                             "get-task-allow": False},
        }

    def test_accepts_matching_distribution_profile(self):
        self.assertEqual(signing.validate_profile(self.profile, "io.github.sck03.lansyra", "TEAM123456"), self.profile["UUID"])

    def test_rejects_wrong_app_or_team(self):
        for bundle, team in (("io.github.sck03.lansyra.tunnel", "TEAM123456"), ("io.github.sck03.lansyra", "WRONG")):
            with self.assertRaises(ValueError):
                signing.validate_profile(self.profile, bundle, team)

    def test_rejects_expired_development_and_missing_capability(self):
        invalid = []
        p = copy.deepcopy(self.profile)
        p["ExpirationDate"] = datetime.datetime(2000, 1, 1)
        invalid.append(p)
        p = copy.deepcopy(self.profile)
        p["Entitlements"]["get-task-allow"] = True
        invalid.append(p)
        p = copy.deepcopy(self.profile)
        p["Entitlements"]["com.apple.developer.networking.networkextension"] = []
        invalid.append(p)
        p = copy.deepcopy(self.profile)
        p["ProvisionedDevices"] = []
        invalid.append(p)
        for profile in invalid:
            with self.assertRaises(ValueError):
                signing.validate_profile(profile, "io.github.sck03.lansyra", "TEAM123456")


if __name__ == "__main__":
    unittest.main()
