"""Audit the final APKs for one SDK and collect their sources and install tools."""
import argparse
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import tarfile
import tempfile
import zipfile
from build_common import ROOT, sha256, source_files
from release_metadata import build_metadata
from validate_sdk import validate_sdk

SERVICE_FILES = ("config", "ocserv.init", "ocserv.upgrade", "ocserv.conf.template")
SERVICE_WRAPPERS = ("ocserv-render", "ocserv-access", "ocserv-certcheck")
sys.path.insert(0, str(ROOT / 'server/tools'))
from luci_assets import ASSETS as UI_ASSETS, TEMPLATE, render_template


def apk_extract(sdk, package, root):
    subprocess.run([str(sdk / "staging_dir/host/bin/apk"), "extract", "--allow-untrusted",
                    "--destination", str(root), str(package)], check=True, timeout=30)


def executable_file(path):
    return path.is_file() and not path.is_symlink() and path.stat().st_mode & 0o111 and not path.stat().st_mode & 0o7000


def shipping_payloads(sdk, packages, output, target):
    """Check the installed files, not the unstripped .pkgdir build cache."""
    source = ROOT / "server/openwrt"
    with tempfile.TemporaryDirectory(prefix="lansyra-production-apk-") as sandbox:
        roots = []
        for package in packages:
            root = Path(sandbox) / package.stem
            root.mkdir()
            apk_extract(sdk, package, root)
            paths = [path.relative_to(root).as_posix() for path in root.rglob("*")]
            if any(path.endswith(".lua") or path.startswith("usr/lib/lua") for path in paths):
                raise RuntimeError(f"Lua runtime file in production APK: {package.name}")
            roots.append(root)
        backend_root, ui_root, service_root = roots

        def check(path, origin, executable=False):
            if not path.is_file():
                raise RuntimeError(f"Cannot locate the packaged runtime file: {path.name}")
            if path.is_symlink() or sha256(path) != sha256(origin) or (executable and not executable_file(path)):
                raise RuntimeError(f"Stale or modified runtime file: {path.name}")

        service = source / "ocserv"
        check(service_root / "etc/init.d/ocserv", service / "files/ocserv.init", True)
        for filename in SERVICE_WRAPPERS:
            check(service_root / "usr/libexec" / filename, service / "native/files" / filename, True)
        for name in ("usr/sbin/ocserv", "usr/sbin/ocserv-worker", "usr/bin/occtl", "usr/bin/ocpasswd"):
            audit_elf(service_root / name, target)
        backend = backend_root / "usr/libexec/lansyra-backend"
        helper = backend_root / "usr/libexec/lansyra-maintenance"
        expected = {backend, helper, backend_root / "lib/apk/packages/lansyra-backend.list"}
        if {path for path in backend_root.rglob("*") if not path.is_dir()} != expected:
            raise RuntimeError("Unexpected native backend payload")
        for binary in (backend, helper):
            audit_elf(binary, target)
            if not executable_file(binary):
                raise RuntimeError(f"Invalid executable mode for {binary.name}")
        dynamic = subprocess.check_output(["readelf", "-d", str(backend)], text=True, timeout=30)
        if not all(re.search(rf"\(NEEDED\).*\[lib{lib}\.so(?:\.[^\]]+)?\]", dynamic)
                   for lib in ("uci", "gnutls", "json-c", "ubus")):
            raise RuntimeError("Missing native SDK shared libraries")
        service_dynamic = subprocess.check_output(["readelf", "-d", str(service_root / "usr/sbin/ocserv")], text=True, timeout=30)
        if re.search(r"\(NEEDED\).*\[lib(lua|luajit)", dynamic + service_dynamic):
            raise RuntimeError("Production backend must not load a Lua interpreter")
        helper_headers = subprocess.check_output(["readelf", "-W", "-l", "-d", str(helper)], text=True, timeout=30)
        if re.search(r"\bINTERP\b|\(NEEDED\)", helper_headers):
            raise RuntimeError("The pre-install helper must be statically linked")
        shutil.copyfile(helper, output / helper.name)
        (output / helper.name).chmod(0o700)

        ui = source / "luci-app-ocserv-easy"
        for origin in sorted((ui / "native/root").rglob("*")):
            if origin.is_file():
                relative = origin.relative_to(ui / "native/root")
                if relative == TEMPLATE:
                    staged = ui_root / relative
                    if staged.is_symlink() or not staged.is_file() or staged.read_bytes() != render_template(ui):
                        raise RuntimeError("Stale or modified runtime file: index.ut")
                    continue
                check(ui_root / relative, origin, relative.parts[:2] in (("etc", "init.d"), ("usr", "libexec"), ("usr", "sbin")))
        ui_hashes = {}
        for origin in sorted((ui / "htdocs" / UI_ASSETS).iterdir()):
            if origin.is_file():
                packaged = ui_root / "www" / UI_ASSETS / origin.name
                check(packaged, origin)
                ui_hashes[origin.name] = sha256(packaged)
        return service_dynamic, dynamic, ui_hashes, backend.stat().st_size, helper.stat().st_size


def shipping_sources():
    """Include only sources and assets used to build the production packages."""
    keep = ("server/native/", "server/openwrt/ocserv/patches/", "server/openwrt/ocserv/native/",
            "server/openwrt/luci-app-ocserv-easy/native/", "server/openwrt/luci-app-ocserv-easy/htdocs/")
    files = {"server/openwrt/targets.json", "server/openwrt/ocserv/Makefile", "server/openwrt/ocserv/Config.in",
             "server/openwrt/luci-app-ocserv-easy/Makefile", "server/openwrt/lansyra-backend/Makefile", "LICENSE"}
    files.update("server/openwrt/ocserv/files/" + name for name in SERVICE_FILES)
    files.update("server/tools/" + name for name in ("install-native.sh", "preflight.sh", "build-ocserv.sh", "luci_assets.py", "add-user.sh", "diagnose-n1.sh"))
    for path in source_files(ROOT, ("server",), ("LICENSE",)):
        name = path.relative_to(ROOT).as_posix()
        if (name in files or name.startswith(keep)) and not name.endswith(".lua"):
            yield path, name


def audit_elf(path, target):
    with path.open("rb") as executable:
        header = executable.read(64)
    endian = "<" if target["elf_data"] == 1 else ">"
    if (len(header) != 64 or header[:4] != b"\x7fELF" or
            header[4] != target["elf_class"] or header[5] != target["elf_data"] or
            struct.unpack_from(endian + "H", header, 18)[0] != target["elf_machine"]):
        raise RuntimeError(f"{path.name} ELF does not match {target['architecture']}")


def audit_native_payload(sdk, package, target):
    relative = Path("usr/libexec/lansyra-native-check")
    index = Path("lib/apk/packages/lansyra-native-check.list")
    # OpenWrt strips the staged .pkgdir tree when creating the APK. Audit the
    # actual payload with the SDK's host tool, never install or run the package.
    with tempfile.TemporaryDirectory(prefix="lansyra-audit-apk-") as directory:
        root = Path(directory)
        apk_extract(sdk, package, root)
        payload = {path.relative_to(root) for path in root.rglob("*")}
        # OpenWrt records the installed paths in package-pack.mk. The package's
        # own index is allowed, but no other metadata or runtime entry point is.
        parents = (set(relative.parents) | set(index.parents)) - {Path(".")}
        binary = root / relative
        inventory = root / index
        if (payload != (parents | {relative, index}) or
                any((root / parent).is_symlink() or not (root / parent).is_dir() for parent in parents) or
                any(path.is_symlink() or not path.is_file() for path in (binary, inventory)) or
                not binary.stat().st_mode & 0o111 or binary.stat().st_mode & 0o7000):
            raise RuntimeError("The native check APK must contain only its executable and OpenWrt package index")
        expected_inventory = f"/{relative.as_posix()}\n".encode("ascii")
        if inventory.stat().st_size != len(expected_inventory) or inventory.read_bytes() != expected_inventory:
            raise RuntimeError("The native check APK has an unexpected OpenWrt package index")
        audit_elf(binary, target)
        dynamic = subprocess.check_output(["readelf", "-d", str(binary)], text=True, timeout=30)
        if not all(re.search(rf"\(NEEDED\).*\[lib{lib}\.so(?:\.[^\]]+)?\]", dynamic) for lib in ("uci", "gnutls", "json-c")):
            raise RuntimeError("Expected shared SDK libuci, json-c and GnuTLS dependencies")
        if re.search(r"\(NEEDED\).*\[lib(lua|luajit)", dynamic):
            raise RuntimeError("The candidate must not load a Lua interpreter")
        return binary.stat().st_size, sha256(binary), dynamic


def package_native_check(sdk, entry, target):
    name = "lansyra-native-check"
    if "CONFIG_USE_APK=y" not in (sdk / ".config").read_text().splitlines():
        raise RuntimeError("The OpenWrt 25.12 SDK must produce APK packages")
    recipe_path = f"server/openwrt/{name}/Makefile"
    recipe = (ROOT / recipe_path).read_text(encoding="utf-8")
    version = re.search(r"(?m)^PKG_VERSION:=(\d+\.\d+\.\d+)$", recipe).group(1)
    release = re.search(r"(?m)^PKG_RELEASE:=(\d+)$", recipe).group(1)
    filename = f"{name}-{version}-r{release}.apk"
    packages = list((sdk / "bin/packages").rglob(filename))
    if len(packages) != 1:
        raise RuntimeError(f"Expected exactly one candidate package: {filename}")
    binary_bytes, binary_sha256, dynamic = audit_native_payload(sdk, packages[0], target)

    out = ROOT / "dist/native-check" / target["architecture"]
    out.mkdir(parents=True, exist_ok=True)
    if any(out.iterdir()):
        raise RuntimeError(f"Native check output must be an empty directory: {out}")
    package = out / filename
    shutil.copyfile(packages[0], package)
    (out / "BUILDINFO.json").write_text(json.dumps({
        "mode": "read-only-native-check", "sdk": entry, "architecture": target["architecture"],
        "apk_architectures": target["apk_architectures"], "package": filename,
        "binary_bytes": binary_bytes, "binary_sha256": binary_sha256, "commit": os.environ.get("GITHUB_SHA", "local"),
    }, indent=2) + "\n", encoding="utf-8")
    (out / "elf-dependencies.txt").write_text(dynamic, encoding="utf-8")
    with tarfile.open(out / "native-check-source.tar.gz", "w:gz") as archive:
        for path in source_files(ROOT, ("server/native",), (recipe_path, "server/tools/build-ocserv.sh", "LICENSE")):
            archive.add(path, arcname=path.relative_to(ROOT).as_posix())
    (out / "SHA256SUMS").write_text("".join(f"{sha256(p)}  {p.name}\n" for p in sorted(out.iterdir())), encoding="ascii")
    print(f"Staged read-only {filename} for {target['architecture']}; {binary_bytes} bytes installed ELF.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("sdk", type=Path)
    parser.add_argument("--native-check", action="store_true", help="package the diagnostic only, never a production bundle")
    args = parser.parse_args()
    sdk = args.sdk.resolve()
    entry = json.loads((sdk / "sdk-info.json").read_text(encoding="utf-8"))
    target = validate_sdk(sdk)
    architecture = target["architecture"]
    if not re.fullmatch(r"25\.12\.\d+", entry["version"]):
        raise RuntimeError("Only OpenWrt 25.12.x packages are supported")
    if args.native_check:
        package_native_check(sdk, entry, target)
        return
    recipe = (ROOT / "server/openwrt/ocserv/Makefile").read_text(encoding="utf-8")
    ocserv_version = re.search(r"(?m)^PKG_VERSION:=(\d+\.\d+\.\d+)$", recipe).group(1)
    source_hash = re.search(r"(?m)^PKG_HASH:=([a-f0-9]{64})$", recipe).group(1)
    ui_recipe = (ROOT / "server/openwrt/luci-app-ocserv-easy/Makefile").read_text(encoding="utf-8")
    ui_version = re.search(r"(?m)^PKG_VERSION:=(\d+\.\d+\.\d+)$", ui_recipe).group(1)
    ui_release = re.search(r"(?m)^PKG_RELEASE:=(\d+)$", ui_recipe).group(1)
    backend_recipe = (ROOT / "server/openwrt/lansyra-backend/Makefile").read_text(encoding="utf-8")
    backend_version = re.search(r"(?m)^PKG_VERSION:=(\d+\.\d+\.\d+)$", backend_recipe).group(1)
    backend_release = re.search(r"(?m)^PKG_RELEASE:=(\d+)$", backend_recipe).group(1)
    ocserv_release = re.search(r"(?m)^PKG_RELEASE:=(\d+)$", recipe).group(1)
    metadata = build_metadata()
    dist = ROOT / "dist"
    dist.mkdir(exist_ok=True)
    name = (f"Lansyra-server-ocserv-{ocserv_version}-r{ocserv_release}-openwrt-{entry['version']}-{architecture}-"
            f"ui-{ui_version}-r{ui_release}-{metadata['release_label']}")
    with tempfile.TemporaryDirectory(prefix="server-", dir=dist) as temporary:
        output = Path(temporary) / name
        output.mkdir(parents=True, exist_ok=True)
        if not re.search(r"(?m)^CONFIG_USE_APK=y$", (sdk / ".config").read_text()):
            raise RuntimeError("The OpenWrt 25.12 SDK must produce APK packages")
        fmt = "apk"
        entry["format"] = fmt
        patterns = (f"lansyra-backend-{backend_version}-r{backend_release}.{fmt}",
                    f"luci-app-ocserv-easy-{ui_version}-r{ui_release}.{fmt}", f"ocserv-{ocserv_version}-r{ocserv_release}.{fmt}")
        packages = sorted({path for pattern in patterns for path in (sdk / "bin/packages").rglob(pattern)})
        for pattern in patterns:
            if len([path for path in packages if path.name == pattern]) != 1:
                raise RuntimeError(f"Expected exactly one current package: {pattern}")
        for package in packages:
            shutil.copyfile(package, output / package.name)

        dynamic, native_dynamic, ui_hashes, backend_bytes, helper_bytes = shipping_payloads(
            sdk, [next(path for path in packages if path.name == pattern) for pattern in patterns], output, target)
        revisions = {}
        for feed in ("base", "packages", "luci"):
            revisions[feed] = subprocess.check_output(["git", "-C", str(sdk / "feeds" / feed), "rev-parse", "HEAD"], text=True).strip()
        info = {**metadata, "ocserv": ocserv_version, "ocserv_release": ocserv_release,
                "management_ui": ui_version, "management_ui_release": ui_release, "sdk": entry, "architecture": architecture,
                "apk_architectures": target["apk_architectures"], "packages": [p.name for p in packages],
                "commit": os.environ.get("GITHUB_SHA", "local"), "feeds": revisions,
                "backend": f"{backend_version}-r{backend_release}", "management_api": 10,
                "backend_bytes": backend_bytes, "maintenance_bytes": helper_bytes,
                "boundary": "SDK compile/ELF validation; firmware ABI and real VPN traffic require device testing."}
        (output / "BUILDINFO.json").write_text(json.dumps(info, indent=2) + "\n", encoding="utf-8")
        (output / "APK-ARCHITECTURES").write_text("\n".join(target["apk_architectures"]) + "\n", encoding="ascii")
        shutil.copyfile(sdk / "feeds.conf", output / "feeds.conf.build")
        for filename in ("preflight.sh", "add-user.sh", "diagnose-n1.sh"):
            shutil.copyfile(ROOT / "server/tools" / filename, output / filename)
        shutil.copyfile(ROOT / "server/tools/install-native.sh", output / "install.sh")
        runtime = ROOT / "server/openwrt/luci-app-ocserv-easy/native/root"
        shutil.copyfile(runtime / "usr/sbin/lansyra-uninstall", output / "uninstall.sh")
        for filename in ("OPENWRT-N1.md", "OPENWRT.md", "SERVER-UI.md", "UNINSTALL.md", "VPN-ONLY-PROXY.md", "WAN.md",
                         "CONNECTION-PROFILE.md", "ROUTER-TESTING.md", "ACCOUNT-ACCESS.md", "NETWORK-TROUBLESHOOTING.md"):
            shutil.copyfile(ROOT / "docs" / filename, output / filename)
        source = output / "source"
        source.mkdir(exist_ok=True)
        archive = sdk / "dl" / f"ocserv-{ocserv_version}.tar.xz"
        if sha256(archive) != source_hash:
            raise RuntimeError("ocserv corresponding source checksum mismatch")
        shutil.copyfile(archive, source / archive.name)
        with tarfile.open(source / "openwrt-recipes.tar.gz", "w:gz") as tar:
            for path, relative in shipping_sources():
                tar.add(path, arcname=relative)
        files = sorted(path for path in output.rglob("*") if path.is_file() and path.name != "SHA256SUMS")
        (output / "SHA256SUMS").write_text("".join(f"{sha256(path)}  {path.relative_to(output).as_posix()}\n" for path in files), encoding="utf-8")
        bundle = output.parent / (output.name + ".zip")
        with zipfile.ZipFile(bundle, "w", zipfile.ZIP_DEFLATED, compresslevel=7) as archive:
            for path in (*files, output / "SHA256SUMS"):
                archive.write(path, output.name + "/" + path.relative_to(output).as_posix(),
                              compress_type=zipfile.ZIP_STORED if path.name.endswith((".apk", ".tar.gz", ".tar.xz"))
                              else zipfile.ZIP_DEFLATED)
        destination = dist / bundle.name
        bundle.replace(destination)
        (dist / f"SHA256SUMS-openwrt-{entry['version']}-{architecture}.txt").write_text(
            f"{sha256(destination)}  {destination.name}\n", encoding="ascii")
        validation = ROOT / "test-results" / f"package-openwrt-{architecture}"
        validation.mkdir(parents=True, exist_ok=True)
        (validation / "ocserv-elf-dependencies.txt").write_text(dynamic, encoding="utf-8")
        (validation / "lansyra-backend-elf-dependencies.txt").write_text(native_dynamic, encoding="utf-8")
        (validation / "ui-assets.json").write_text(json.dumps(ui_hashes, indent=2) + "\n", encoding="utf-8")
        print(f"Collected {len(packages)} {fmt} packages; kernel modules are not included.")
        print(f"Created {destination} ({destination.stat().st_size} bytes)")

if __name__ == "__main__":
    main()
