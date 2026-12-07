"""Run the native client regressions on Windows using only system DLL search paths."""
import argparse
import ctypes
from ctypes import wintypes
import json
import os
from pathlib import Path, PurePosixPath
import platform
import subprocess
import sys
import tempfile
import time
import zipfile

from build_common import ROOT, sha256, version


def run(command, cwd, environment, output, name, timeout=120):
    result = subprocess.run([str(value) for value in command], cwd=cwd, env=environment,
                            capture_output=True, timeout=timeout)
    stdout = result.stdout.decode("utf-8", "replace")
    stderr = result.stderr.decode("utf-8", "replace")
    (output / f"{name}.log").write_text(stdout + stderr, encoding="utf-8")
    if result.returncode:
        raise RuntimeError(f"{name} failed ({result.returncode}):\n{stdout}\n{stderr}")
    print(f"{name}: passed", flush=True)
    return json.loads(stdout.splitlines()[-1]) if stdout.strip().startswith("{") else {}


def smoke_test(executable, directory, environment, language):
    """Inspect only the process created here; never send input to another application's windows."""
    directory.mkdir()
    if language == "en":
        (directory / "preferences.json").write_text(json.dumps({
            "schema": 1, "language": "en",
        }), encoding="utf-8")
    user32 = ctypes.WinDLL("user32", use_last_error=True)
    callback_type = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
    user32.EnumWindows.argtypes = [callback_type, wintypes.LPARAM]
    user32.GetWindowThreadProcessId.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.DWORD)]
    user32.GetClassNameW.argtypes = [wintypes.HWND, wintypes.LPWSTR, ctypes.c_int]
    user32.GetWindowTextW.argtypes = [wintypes.HWND, wintypes.LPWSTR, ctypes.c_int]
    user32.PostMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM]
    with subprocess.Popen([str(executable), "--data-dir", str(directory)],
                          cwd=executable.parent, env=environment) as process:
        window = None

        @callback_type
        def find_window(handle, _):
            nonlocal window
            pid = wintypes.DWORD()
            user32.GetWindowThreadProcessId(handle, ctypes.byref(pid))
            if pid.value == process.pid:
                name = ctypes.create_unicode_buffer(128)
                user32.GetClassNameW(handle, name, len(name))
                if name.value == "Lansyra.Main":
                    window = handle
                    return False
            return True

        try:
            deadline = time.monotonic() + 15
            while time.monotonic() < deadline and process.poll() is None:
                user32.EnumWindows(find_window, 0)
                if window:
                    break
                time.sleep(0.05)
            if not window:
                raise RuntimeError(f"Portable executable did not create its {language} window")
            title = ctypes.create_unicode_buffer(256)
            user32.GetWindowTextW(window, title, len(title))
            expected = "岚序 Lansyra"
            if title.value != expected:
                raise RuntimeError(f"Portable executable has incorrect {language} title: {title.value}")
            user32.PostMessageW(window, 0x0010, 0, 0)  # WM_CLOSE, this test process only.
            if process.wait(timeout=10):
                raise RuntimeError("Portable executable did not shut down cleanly")
            return {"language": language, "title": title.value, "passed": True}
        finally:
            if process.poll() is None:
                process.kill()
                process.wait(timeout=5)


def validate_package_members(archive):
    required = {"Lansyra.exe", "wintun.dll", "vpnc-script-win.js", "BUILDINFO.json",
                "THIRD-PARTY-NOTICES.md", "使用说明.txt"}
    roots, files = set(), set()
    for member in archive.infolist():
        if member.is_dir():
            continue
        parts = PurePosixPath(member.filename).parts
        if len(parts) < 2 or ".." in parts or "\\" in member.filename:
            raise RuntimeError("Unexpected portable package path")
        roots.add(parts[0])
        relative = "/".join(parts[1:])
        if relative in files or not (relative in required or
                                    (len(parts) == 3 and parts[1] == "licenses" and parts[2].endswith(".txt"))):
            raise RuntimeError("Unexpected file in portable package: " + member.filename)
        files.add(relative)
    if len(roots) != 1 or not required.issubset(files) or "licenses/Application-GPL-3.0.txt" not in files:
        raise RuntimeError("Portable package is missing runtime files or licenses")


def inspect_package(package, output, environment):
    with tempfile.TemporaryDirectory(prefix="package-", dir=output) as temporary:
        directory = Path(temporary)
        with zipfile.ZipFile(package) as archive:
            validate_package_members(archive)
            for member in archive.infolist():
                if not (directory / member.filename).resolve().is_relative_to(directory.resolve()):
                    raise RuntimeError("Package member escapes its directory")
            archive.extractall(directory)
        folders = list(directory.iterdir())
        if len(folders) != 1 or not folders[0].is_dir():
            raise RuntimeError("Unexpected portable package layout")
        folder = folders[0]
        info = json.loads((folder / "BUILDINFO.json").read_text(encoding="utf-8"))
        if info["version"] != version():
            raise RuntimeError("Package version differs from the tested source")
        library = ctypes.WinDLL("version", use_last_error=True)
        library.GetFileVersionInfoSizeW.argtypes = [wintypes.LPCWSTR, ctypes.POINTER(wintypes.DWORD)]
        library.GetFileVersionInfoW.argtypes = [wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD, ctypes.c_void_p]
        library.VerQueryValueW.argtypes = [ctypes.c_void_p, wintypes.LPCWSTR,
                                         ctypes.POINTER(ctypes.c_void_p), ctypes.POINTER(wintypes.UINT)]
        executable = str(folder / "Lansyra.exe")
        size = library.GetFileVersionInfoSizeW(executable, None)
        if not size:
            raise RuntimeError("Executable version resource is missing")
        resource = ctypes.create_string_buffer(size)
        if not library.GetFileVersionInfoW(executable, 0, size, resource):
            raise ctypes.WinError(ctypes.get_last_error())
        for key, expected in (("FileVersion", version()), ("ProductVersion", version()),
                              ("ProductName", "岚序 Lansyra"), ("OriginalFilename", "Lansyra.exe")):
            value, length = ctypes.c_void_p(), wintypes.UINT()
            if not library.VerQueryValueW(resource, "\\StringFileInfo\\040904b0\\" + key,
                                          ctypes.byref(value), ctypes.byref(length)):
                raise RuntimeError(f"Executable has no {key} resource")
            if not length.value or ctypes.wstring_at(value, length.value - 1) != expected:
                raise RuntimeError(f"Executable {key} does not match the current product")
        if sha256(folder / "wintun.dll") != info["wintun_sha256"]:
            raise RuntimeError("Wintun checksum mismatch")
        if sha256(folder / "vpnc-script-win.js") != sha256(ROOT / "client/vendor/vpnc-script-win.js"):
            raise RuntimeError("Package has an outdated routing script")
        subprocess.run([sys.executable, str(ROOT / "scripts/audit-pe.py"),
                        str(folder / "Lansyra.exe"), "--output", str(output / "package-imports.json")],
                       env=environment, check=True, capture_output=True)
        report = json.loads((output / "package-imports.json").read_text(encoding="utf-8"))
        if report["architecture"] != info["architecture"]:
            raise RuntimeError("Package architecture mismatch")
        info["startup"] = [smoke_test(folder / "Lansyra.exe", directory / language, environment, language)
                           for language in ("zh-CN", "en")]
        return info


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--package", type=Path)
    parser.add_argument("--network", action="store_true", help="Run Wintun tests on an isolated administrator test machine")
    args = parser.parse_args()
    if os.name != "nt":
        parser.error("Run native regressions on Windows; Linux is used for cross compilation.")
    build, output = args.build.resolve(), args.output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    environment = dict(os.environ, PYTHONUTF8="1")
    system = Path(os.environ["SystemRoot"])
    environment["PATH"] = os.pathsep.join(str(p) for p in (system / "System32", system))
    report = {"version": version(), "platform": platform.platform(), "tests": {}}
    if args.package:
        report["package"] = inspect_package(args.package, output, environment)
    for name, executable in (("crypto", "native_crypto_tests.exe"), ("storage", "native_storage_tests.exe"), ("connections", "native_connection_tests.exe"), ("profiles", "native_model_tests.exe"), ("ui", "native_ui_tests.exe"),
                             ("script_runner", "native_script_tests.exe"), ("route_recovery", "native_route_recovery_tests.exe"), ("resources", "native_resource_tests.exe"), ("proxy", "native_proxy_tests.exe"), ("dpi", "native_dpi_tests.exe")):
        arguments = [build / executable, output / name]
        if name == "profiles":
            arguments.append(ROOT / "client/tests/public-profiles")
        report["tests"][name] = run(arguments, build, environment, output, name)
    report["tests"]["authentication"] = run(
        [sys.executable, ROOT / "client/tests/auth_integration.py", "--client", build / "native_session_tests.exe",
         "--output", output / "authentication"], ROOT, environment, output, "authentication", timeout=300)
    if args.network:
        report["tests"]["network_policy"] = run(
            [build / "native_policy_tests.exe", "--allow-network-changes"],
            build, environment, output, "network-policy")
        report["tests"]["tunnel"] = run(
            [sys.executable, ROOT / "client/tests/tunnel_integration.py", "--client", build / "native_session_tests.exe",
             "--output", output / "tunnel", "--allow-network-changes"],
            ROOT, environment, output, "tunnel", timeout=360)
    report["passed"] = True
    report["boundary"] = ("Isolated Windows Wintun/CSTP and 198.18.0.0/24 route tests; no real VPN server."
                          if args.network else "Native Windows UI, DPAPI and loopback TLS; no adapter or routes were created.")
    (output / "results.json").write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(report, ensure_ascii=False))


if __name__ == "__main__":
    main()
