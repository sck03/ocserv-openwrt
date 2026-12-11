#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Linux host checks. OpenWrt ABI libraries match the pinned stable SDK.
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
json_version=${1:-0.18}
case "$json_version" in 0.18|0.19) ;; *) printf '%s\n' 'Expected json-c 0.18 or 0.19' >&2; exit 2;; esac
work="$root/build/server-native-host/json-c-$json_version"
prefix="$work/prefix"
mkdir -p "$work"
fetch() {
    name=$1
    repository=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))[sys.argv[2]]["repository"])' "$root/server/native/dependencies.json" "$name")
    revision=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))[sys.argv[2]]["commit"])' "$root/server/native/dependencies.json" "$name")
    if [ "$name" = json-c ] && [ "$json_version" = 0.18 ]; then
        revision=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["json-c"]["baseline"]["commit"])' "$root/server/native/dependencies.json")
    fi
    if [ ! -d "$work/$name/.git" ]; then
        git init -q "$work/$name"
        git -C "$work/$name" remote add origin "$repository"
    fi
    git -C "$work/$name" fetch -q --depth=1 "$repository" "$revision"
    git -C "$work/$name" checkout -q --detach "$revision"
    test "$(git -C "$work/$name" rev-parse HEAD)" = "$revision"
}
fetch json-c
fetch libubox
fetch uci
fetch ubus
cmake -S "$work/json-c" -B "$work/json-c-build" -G Ninja \
    -DCMAKE_BUILD_TYPE=Debug -DCMAKE_INSTALL_PREFIX="$prefix" -DCMAKE_INSTALL_LIBDIR=lib \
    -DBUILD_SHARED_LIBS=OFF -DBUILD_TESTING=OFF -DBUILD_APPS=OFF -DCMAKE_POSITION_INDEPENDENT_CODE=ON
cmake --build "$work/json-c-build" --target install --parallel 2
export PKG_CONFIG_PATH="$prefix/lib/pkgconfig${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}"
cmake -S "$work/libubox" -B "$work/libubox-build" -G Ninja \
    -DCMAKE_BUILD_TYPE=Debug -DCMAKE_INSTALL_PREFIX="$prefix" -DCMAKE_PREFIX_PATH="$prefix" -DBUILD_LUA=OFF -DBUILD_EXAMPLES=OFF
cmake --build "$work/libubox-build" --target install --parallel 2
cmake -S "$work/uci" -B "$work/uci-build" -G Ninja \
    -DCMAKE_BUILD_TYPE=Debug -DCMAKE_INSTALL_PREFIX="$prefix" -DCMAKE_INSTALL_LIBDIR=lib -DCMAKE_PREFIX_PATH="$prefix" -DBUILD_LUA=OFF
cmake --build "$work/uci-build" --target install --parallel 2
cmake -S "$work/ubus" -B "$work/ubus-build" -G Ninja \
    -DCMAKE_BUILD_TYPE=Debug -DCMAKE_INSTALL_PREFIX="$prefix" -DCMAKE_PREFIX_PATH="$prefix" -DBUILD_LUA=OFF -DBUILD_EXAMPLES=OFF
cmake --build "$work/ubus-build" --target install --parallel 2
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
