#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Linux host checks. OpenWrt production binaries use the SDK's own libraries.
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
work="$root/build/server-native-host"
prefix="$work/prefix"
mkdir -p "$work"
fetch() {
    name=$1
    revision=$2
    if [ ! -d "$work/$name/.git" ]; then
        git init -q "$work/$name"
        git -C "$work/$name" remote add origin "https://github.com/openwrt/$name.git"
    fi
    git -C "$work/$name" fetch -q --depth=1 origin "$revision"
    git -C "$work/$name" checkout -q --detach "$revision"
}
fetch libubox 859f7dc923ed3bc9c4f33f8acbd4487fcf1d0bf7
fetch uci 74f6277aabffc943d026f406df57c22595134c42
cmake -S "$work/libubox" -B "$work/libubox-build" -G Ninja \
    -DCMAKE_BUILD_TYPE=Debug -DCMAKE_INSTALL_PREFIX="$prefix" -DBUILD_LUA=OFF -DBUILD_EXAMPLES=OFF
cmake --build "$work/libubox-build" --target install --parallel 2
cmake -S "$work/uci" -B "$work/uci-build" -G Ninja \
    -DCMAKE_BUILD_TYPE=Debug -DCMAKE_INSTALL_PREFIX="$prefix" -DCMAKE_INSTALL_LIBDIR=lib -DCMAKE_PREFIX_PATH="$prefix" -DBUILD_LUA=OFF
cmake --build "$work/uci-build" --target install --parallel 2
export LD_LIBRARY_PATH="$prefix/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
cmake -S "$root/server/native" -B "$work/tests" -G Ninja \
    -DCMAKE_BUILD_TYPE=Debug -DCMAKE_PREFIX_PATH="$prefix" \
    -DCMAKE_C_FLAGS='-fsanitize=address,undefined -fno-omit-frame-pointer' \
    -DCMAKE_EXE_LINKER_FLAGS='-fsanitize=address,undefined'
cmake --build "$work/tests" --parallel 2
ASAN_OPTIONS=detect_leaks=1:abort_on_error=1 UBSAN_OPTIONS=halt_on_error=1 \
    ctest --test-dir "$work/tests" --output-on-failure
ASAN_OPTIONS=detect_leaks=1:abort_on_error=1 UBSAN_OPTIONS=halt_on_error=1 \
    python3 "$root/tests/server_native_policy_tests.py" --probe "$work/tests/lansyra_policy_probe"
