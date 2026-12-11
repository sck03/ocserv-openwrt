#!/usr/bin/env bash
# Run on Linux, inside an SDK supplied for the intended firmware. Does not touch a router.
set -euo pipefail
sdk=${1:?Usage: build-ocserv.sh /absolute/path/to/matching-openwrt-sdk [--native-check-only]}
mode=${2:-}
[[ $# -le 2 && ( -z "$mode" || "$mode" = --native-check-only ) ]] || { printf '%s\n' 'Unknown build mode.' >&2; exit 2; }
[[ $(uname -s) == Linux ]] || { printf '%s\n' 'An OpenWrt SDK requires a Linux build host.' >&2; exit 1; }
available_cpus=$(nproc)
build_jobs=${BUILD_JOBS:-auto}
if [[ "$build_jobs" == auto ]]; then build_jobs=$available_cpus; fi
[[ "$build_jobs" =~ ^[1-9][0-9]*$ ]] || { printf '%s\n' 'BUILD_JOBS must be auto or a positive integer.' >&2; exit 1; }
printf 'Build parallelism: %s jobs; available runner CPUs: %s\n' "$build_jobs" "$available_cpus"
sdk=$(realpath "$sdk")
feed=$(cd "$(dirname "$0")/../openwrt" && pwd)
[[ -f "$sdk/include/toplevel.mk" && -x "$sdk/scripts/feeds" ]] || { printf '%s\n' 'Not an OpenWrt SDK directory.' >&2; exit 1; }
[[ "$feed" != *' '* && "$sdk" != *' '* ]] || { printf '%s\n' 'OpenWrt SDK paths cannot contain spaces.' >&2; exit 1; }
cd "$sdk"
[[ ! -e package/ocserv-easy ]] || { printf '%s\n' 'Use a fresh SDK: package/ocserv-easy already exists.' >&2; exit 1; }
[[ -f feeds.conf ]] || cp feeds.conf.default feeds.conf
if [[ "$mode" == --native-check-only ]]; then
    ./scripts/feeds update base packages
    # The SDK's base feed is indexed, not installed. Dependency names in the
    # out-of-tree recipe cannot select packages until their recipes are linked.
    native_dependencies=(libjson-c libuci libubus libubox libblobmsg-json libgnutls)
    ./scripts/feeds install "${native_dependencies[@]}" libcrypt-compat
    native="$feed/../native"
    destination=package/ocserv-easy/lansyra-native-check
    mkdir -p "$destination/src"
    cp "$feed/lansyra-native-check/Makefile" "$destination/"
    cp "$native/"*.c "$native/"*.h "$native/CMakeLists.txt" "$destination/src/"
    touch .config
    sed -i -E '/^(CONFIG_(ALL|ALL_NONSHARED|ALL_KMODS|PACKAGE_lansyra-native-check)=|# CONFIG_(ALL|ALL_NONSHARED|ALL_KMODS|PACKAGE_lansyra-native-check) is not set$)/d' .config
    printf '%s\n' 'CONFIG_ALL=n' 'CONFIG_ALL_NONSHARED=n' 'CONFIG_ALL_KMODS=n' 'CONFIG_PACKAGE_lansyra-native-check=m' >> .config
    make defconfig
    grep -q '^CONFIG_USE_APK=y$' .config
    grep -Eq '^CONFIG_PACKAGE_lansyra-native-check=(y|m)$' .config
    if grep -q '^CONFIG_USE_GLIBC=y$' .config; then
        native_dependencies+=(libcrypt-compat)
    fi
    for dependency in "${native_dependencies[@]}"; do
        grep -Eq "^CONFIG_PACKAGE_${dependency}=(y|m)$" .config || {
            printf 'Missing OpenWrt SDK dependency: %s\n' "$dependency" >&2
            exit 1
        }
    done
    python3 "$feed/../../scripts/validate_sdk.py" "$sdk"
    make -j"$build_jobs" package/ocserv-easy/lansyra-native-check/compile V=s
    find bin -type f -name 'lansyra-native-check-*.apk' -print
    exit 0
fi
./scripts/feeds update base packages luci
# Keep project recipes inside the SDK package tree. A src-link into a different
# Git checkout can produce an empty package index with SDK metadata scanning.
mkdir -p package/ocserv-easy
cp -a "$feed/ocserv" "$feed/luci-app-ocserv-easy" package/ocserv-easy/
chmod 0755 package/ocserv-easy/luci-app-ocserv-easy/root/etc/init.d/ocserv-easy-guard
chmod 0755 package/ocserv-easy/luci-app-ocserv-easy/root/usr/libexec/ocserv-easy-guard
# Install only needed build recipes and their dependencies. Installing every
# feed package introduces unrelated Kconfig/provider conflicts into an SDK.
./scripts/feeds install libgnutls certtool libev libncurses libreadline libprotobuf-c \
    luci-compat luci-lib-nixio luci-lib-jsonc
touch .config
for symbol in ALL ALL_NONSHARED ALL_KMODS PACKAGE_ocserv PACKAGE_luci-app-ocserv PACKAGE_luci-app-ocserv-easy LUCI_LANG_zh_Hans OCSERV_PAM OCSERV_RADIUS OCSERV_LIBOATH OCSERV_PROTOBUF OCSERV_SECCOMP; do
    sed -i "/^CONFIG_${symbol}=/d; /^# CONFIG_${symbol} is not set$/d" .config
done
cat >> .config <<'CONFIG'
CONFIG_ALL=n
CONFIG_ALL_NONSHARED=n
CONFIG_ALL_KMODS=n
CONFIG_PACKAGE_ocserv=m
# CONFIG_PACKAGE_luci-app-ocserv is not set
CONFIG_PACKAGE_luci-app-ocserv-easy=m
CONFIG_LUCI_LANG_zh_Hans=y
# CONFIG_OCSERV_PAM is not set
# CONFIG_OCSERV_RADIUS is not set
# CONFIG_OCSERV_LIBOATH is not set
# CONFIG_OCSERV_SECCOMP is not set
CONFIG_OCSERV_PROTOBUF=y
CONFIG
make defconfig
grep -q '^CONFIG_USE_APK=y$' .config || { printf '%s\n' 'Use an OpenWrt 25.12 APK SDK.' >&2; exit 1; }
grep -Eq '^CONFIG_PACKAGE_ocserv=(y|m)$' .config
grep -Eq '^CONFIG_PACKAGE_luci-app-ocserv-easy=(y|m)$' .config
python3 "$feed/../../scripts/validate_sdk.py" "$sdk"
make package/ocserv-easy/ocserv/download V=s
make -j"$build_jobs" package/ocserv-easy/ocserv/compile V=s
make -j"$build_jobs" package/ocserv-easy/luci-app-ocserv-easy/compile V=s
printf '%s\n' 'ocserv and LuCI output packages (match firmware ABI before installation):'
find bin -type f \( -name 'ocserv-*.apk' -o -name 'luci-*ocserv*.apk' \) -print
