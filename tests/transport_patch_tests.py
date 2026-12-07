"""Compile and execute the pinned upstream functions after applying shared patches."""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tarfile
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
from build_common import download_verified


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", type=Path)
    parser.add_argument("--cc", default=os.environ.get("CC", "gcc"))
    parser.add_argument("--patch", default="patch")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="lansyra-transport-") as folder:
        work = Path(folder)
        if args.source:
            source = args.source
        else:
            manifest = json.loads((ROOT / "scripts/sources.json").read_text(encoding="utf-8"))
            name, entry = next((key, value) for key, value in manifest.items() if key.startswith("openconnect-"))
            archive = work / name
            download_verified(archive, entry["url"], entry["sha256"])
            with tarfile.open(archive) as package:
                package.extractall(work, filter="data")
            source = work / name.removesuffix(".tar.gz")
        for name in ("ssl.c", "mainloop.c", "library.c"):
            shutil.copyfile(source / name, work / name)
        for patch in sorted((ROOT / "client/patches/openconnect-common").glob("*.patch")):
            subprocess.run([args.patch, "--batch", "--forward", "--fuzz=0", "-p1", "-i", str(patch)], cwd=work, check=True)
        ssl = (work / "ssl.c").read_text(encoding="utf-8")
        loop = (work / "mainloop.c").read_text(encoding="utf-8")
        fixture = (ROOT / "tests/transport_fixture.c").read_text(encoding="utf-8")
        fixture = fixture.replace("/* @UDP_FUNCTIONS@ */", ssl[ssl.index("int udp_sockaddr("):ssl.index("int ssl_reconnect(")])
        fixture = fixture.replace("/* @MAINLOOP_FUNCTION@ */", loop[loop.index("int openconnect_mainloop("):loop.index("int ka_check_deadline(")])
        (work / "fixture.c").write_text(fixture, encoding="utf-8")
        executable = work / ("fixture.exe" if os.name == "nt" else "fixture")
        command = [args.cc, "-std=c11", "-O0", "-g", str(work / "fixture.c"), "-o", str(executable)]
        if os.name == "nt": command += ["-lws2_32"]
        subprocess.run(command, check=True, timeout=60)
        subprocess.run([str(executable)], check=True, timeout=5)
        library = (work / "library.c").read_text(encoding="utf-8")
        lifecycle = (ROOT / "tests/core_lifecycle_fixture.c").read_text(encoding="utf-8")
        lifecycle = lifecycle.replace("/* @COMMAND_INIT@ */", library[library.index("\tvpninfo->need_poll_cmd_fd = -1;"):library.index("\tinit_pkt_queue(")])
        start = library.index("\tvpninfo->http_auth[AUTH_TYPE_BASIC].state = AUTH_DEFAULT_DISABLED;")
        start = library.index("\n", start) + 1
        lifecycle = lifecycle.replace("/* @BROWSER_INIT@ */", library[start:library.index("\tvpninfo->localname = NULL;", start)])
        start = library.index("\tif (vpninfo->cmd_fd_write >= 0) {")
        lifecycle = lifecycle.replace("/* @COMMAND_FREE@ */", library[start:library.index("\n\t}", start) + 3])
        (work / "lifecycle.c").write_text(lifecycle, encoding="utf-8")
        subprocess.run([args.cc, "-std=c11", str(work / "lifecycle.c"), "-o", str(executable)], check=True, timeout=60)
        subprocess.run([str(executable)], check=True, timeout=5)

if __name__ == "__main__": main()
