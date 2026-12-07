#!/usr/bin/env python3
"""Fetch verified inputs for full mobile builds or Android source compilation."""
import argparse
import json
from pathlib import Path
import shutil
import tarfile
import importlib.util
import subprocess
from build_common import ROOT, download_verified

MANIFEST = ROOT / "mobile/sources.json"


def fetch(entry, downloads):
    name = entry["filename"]
    if Path(name).name != name or "\\" in name or name in ("", ".", ".."):
        raise ValueError(f"Invalid source archive name: {name}")
    archive = downloads / name
    download_verified(archive, entry["url"], entry["sha256"])
    return archive


def unpack(archive, destination, directory):
    # Each run starts in a new work directory. Never trust an extracted cache.
    with tarfile.open(archive) as source:
        for member in source.getmembers():
            if member.name.split("/")[0] != directory:
                raise ValueError(f"Unexpected archive root: {member.name}")
        source.extractall(destination, filter="data")


def prepare(platform, *, app_only=False):
    if app_only and platform != "android":
        raise ValueError("Application-only preparation is supported only for Android")
    entries = json.loads(MANIFEST.read_text(encoding="utf-8"))
    work = ROOT / ("build/desktop" if platform == "macos" else "build/mobile") / platform
    if work.exists():
        raise FileExistsError(f"Move the previous build directory before rebuilding: {work}")
    downloads = ROOT / ".tools/mobile-downloads"
    downloads.mkdir(parents=True, exist_ok=True)
    selected = ["openconnect", "openssl", "libxml2"]
    if platform == "android":
        selected += ["opentunnel", "lz4"]
    if app_only:
        selected = ["opentunnel"]
    archives = {key: fetch(entries[key], downloads) for key in selected}
    work.mkdir(parents=True, exist_ok=False)
    if platform == "android":
        unpack(archives["opentunnel"], work, entries["opentunnel"]["directory"])
        app = work / entries["opentunnel"]["directory"]
        app.rename(work / "app")
        app = work / "app"
        cache = app / "native/build/downloads"
        cache.mkdir(parents=True)
        for key in selected:
            if key != "opentunnel":
                shutil.copy2(archives[key], cache / entries[key]["filename"])
        spec = importlib.util.spec_from_file_location("android_prepare", ROOT / "scripts/prepare-mobile-android.py")
        android = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(android)
        android.prepare(app, ROOT)
    else:
        for key in selected:
            unpack(archives[key], work, entries[key]["directory"])
        for patch in sorted((ROOT / "client/patches/openconnect-common").glob("*.patch")):
            subprocess.run(["patch", "--batch", "--forward", "--fuzz=0", "-p1", "-i", str(patch)],
                           cwd=work / entries["openconnect"]["directory"], check=True)
    (work / "BUILDINFO.json").write_text(json.dumps(
        {key: entries[key] for key in selected}, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("platform", choices=["android", "ios", "macos"])
    parser.add_argument("--app-only", action="store_true", help="Prepare Android Kotlin/Java compile checks without native archives")
    args = parser.parse_args()
    prepare(args.platform, app_only=args.app_only)
