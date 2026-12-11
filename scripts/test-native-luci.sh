#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
set -eu
[ "$(uname -s)" = Linux ] || { echo 'Run the LuCI bridge fixture on Linux.' >&2; exit 1; }
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
backend=$1
source_url=https://github.com/jow-/ucode.git
# Same interpreter revision as the OpenWrt 25.12 SDK, not upstream master.
commit=b885dd0fe1e974551fb1233ca5f3aa74d80b74d9
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
git init -q "$work/source"
git -C "$work/source" -c advice.detachedHead=false fetch -q --depth=1 "$source_url" "$commit"
git -C "$work/source" -c advice.detachedHead=false checkout -q --detach FETCH_HEAD
cmake -S "$work/source" -B "$work/build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DFS_SUPPORT=ON -DRESOLV_SUPPORT=OFF -DSOCKET_SUPPORT=OFF -DDIGEST_SUPPORT=OFF -DZLIB_SUPPORT=OFF
cmake --build "$work/build" --parallel 2
python3 -B "$root/tests/server_native_luci_tests.py" "$work/build/ucode" "$work/build" "$backend"
