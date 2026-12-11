#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# OpenWrt 25.12, local signed/checksummed distribution only. No Lua bootstrap.
set -eu
umask 077
fail() { echo "$*" >&2; exit 1; }
exists() { [ -e "$1" ] || [ -L "$1" ]; }
cd "$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd)"
[ "$(id -u)" = 0 ] || fail '请以 root 运行此脚本。'
mode=install previous=''
case "$#:${1:-}" in
    0:) ;;
    1:--recover) mode=recover ;;
    2:--rollback-dir) previous=$(CDPATH='' cd -- "$2" && pwd) ;;
    *) fail '用法：sh install.sh [--rollback-dir 已安装版本的套装目录 | --recover]' ;;
esac
helper="$PWD/lansyra-maintenance"
[ -f "$helper" ] && [ ! -L "$helper" ] || fail '缺少原生维护工具，请解压完整套装。'
if [ "${OCSERV_EASY_LOCK_OWNER:-}" != "$$" ] || [ ! -x "$helper" ] || ! "$helper" owns "$$"; then
    [ -s SHA256SUMS ] && sha256sum -c SHA256SUMS >/dev/null || fail '套装校验失败。'
    sh ./preflight.sh
    device_arch=$(sh ./preflight.sh --architecture)
    grep -Fqx -- "$device_arch" APK-ARCHITECTURES || fail "套装与固件软件包架构不匹配：$device_arch"
    chmod 0700 "$helper"
    exec "$helper" lock /bin/sh "$PWD/$(basename -- "$0")" "$@"
fi
run() { "$helper" run "$@"; }
pending=/etc/ocserv/easy-install-pending
network=/etc/ocserv/easy-install-network
upgrade=/etc/ocserv/easy-upgrade-pending
pin=.lansyra-rollback-runtime
init=/etc/init.d/ocserv
guard=/etc/init.d/ocserv-easy-guard
for path in /etc/ocserv /etc/config/ocserv "$pending" "$network" "$upgrade"; do
    [ ! -L "$path" ] || fail "拒绝操作符号链接：$path"
done
for record in /etc/lansyra-uninstall /etc/ocserv/easy-transaction/state.json /etc/ocserv/easy-guard/state.json; do
    if exists "$record"; then fail "存在待恢复事务：$record。请用原版本完成恢复后重试。"; fi
done
for package in ocserv firewall dhcp openclash nikki momo; do
    [ -z "$(uci -q changes "$package")" ] || fail "存在未应用的 $package 配置修改。"
done

status() {
    [ -x "$init" ] || return 1
    result=0
    run 5 "$init" status >/dev/null 2>&1 || result=$?
    case "$result" in 0) return 0 ;; 1|3) return 1 ;; *) fail "ocserv 状态检查失败（$result）。" ;; esac
}
ready() { status && run 4 /usr/bin/occtl -j show status >/dev/null 2>&1; }
wait_state() {
    for attempt in 1 2 3 4 5 6 7 8 9 10; do
        case "$1" in
            0) if ! status; then return 0; fi ;;
            1) if ready; then return 0; fi ;;
        esac
        sleep 1
    done
    return 1
}
set_vpn_state() {
    run 15 "$init" "$1" || return 1
    if [ "$2" = 1 ]; then
        LANSYRA_INSTALL_START=1 run 45 "$init" start && wait_state 1 || return 1
    elif status; then
        run 45 "$init" stop && wait_state 0 || return 1
    fi
}
local_apk() {
    name=$1 path=$2
    [ -f "$path" ] && [ ! -L "$path" ] || return 1
    version=${path##*/}; version=${version#"$name"-}; version=${version%.apk}
    case "$version" in ''|*[!0-9A-Za-z.+_-]*) return 1 ;; esac
    apk info -e "$name=$version" >/dev/null 2>&1
}
check_apk_plan() {
    # Package transactions are not killed by a generic timeout: APK must be
    # allowed to finish updating its database. Never pull kernel replacements.
    apk add --simulate --allow-untrusted "$@" > "$plan" 2>&1 || { cat "$plan" >&2; return 1; }
    if grep -Ei '(installing|upgrading|downgrading|replacing|purging|removing).*(kernel|kmod-)' "$plan" >/dev/null; then
        echo '软件包计划涉及内核或内核模块，已停止。' >&2; return 1
    fi
}
recover_network() {
    [ -d "$network" ] || return 0
    [ "$(cat "$network/format" 2>/dev/null)" = 1 ] || return 1
    if [ -f "$network/complete" ]; then
        cmp -s /etc/config/firewall "$network/after" || return 1
        rm -f "$pending" || return 1
    elif [ -f "$network/prepared" ]; then
        if ! cmp -s /etc/config/firewall "$network/before"; then
            "$helper" replace "$network/before" /etc/config/firewall "$network/after" || return 1
        fi
        run 30 /etc/init.d/firewall reload || return 1
    fi
    rm -rf -- "$network" && sync
}
check_backup_path() {
    case "$1" in /root/lansyra-before-install-*) suffix=${1#/root/lansyra-before-install-} ;; *) return 1 ;; esac
    case "$suffix" in ''|*[!a-zA-Z0-9]*) return 1 ;; esac
    [ -d "$1" ] && [ ! -L "$1" ]
}
drop_pin() {
    apk info -e "$pin" >/dev/null 2>&1 || return 0
    apk del "$pin"
}
rollback_upgrade() {
    [ -d "$upgrade" ] && [ "$(cat "$upgrade/format")" = 1 ] || return 1
    saved=$(cat "$upgrade/backup") && check_backup_path "$saved" || return 1
    boot=$(cat "$upgrade/boot") && was_running=$(cat "$upgrade/running") && guard_boot=$(cat "$upgrade/guard") || return 1
    case "$boot:$was_running:$guard_boot" in enable:[01]:enable|enable:[01]:disable|disable:[01]:enable|disable:[01]:disable) ;; *) return 1 ;; esac
    # An outside change or unexpected conffile replacement is not ours to
    # overwrite. Recovery material remains available for explicit review.
    cmp -s /etc/config/ocserv "$saved/ocserv.uci" || return 1
    (cd "$upgrade" && sha256sum -c SHA256SUMS >/dev/null) || return 1
    if status; then run 45 "$init" stop && wait_state 0 || return 1; fi
    set -- "$upgrade"/*.apk
    check_apk_plan --no-network "$@" && apk add --no-network --allow-untrusted "$@" || return 1
    local_apk luci-app-ocserv-easy "$upgrade"/luci-app-ocserv-easy-*.apk && local_apk ocserv "$upgrade"/ocserv-*.apk || return 1
    if [ -f "$upgrade/legacy" ] && apk info -e lansyra-backend >/dev/null 2>&1; then
        apk del lansyra-backend || return 1
    fi
    cmp -s /etc/config/ocserv "$saved/ocserv.uci" || return 1
    set_vpn_state "$boot" "$was_running" || return 1
    run 15 "$guard" "$guard_boot" || return 1
    if [ "$guard_boot" = enable ]; then run 30 "$guard" restart || return 1; fi
    run 20 /etc/init.d/rpcd restart || return 1
    drop_pin || return 1
    mv "$upgrade" "$saved/rolled-back" && sync
}
plan=$(mktemp /tmp/lansyra-apk-plan.XXXXXX)
stage=''
armed=0
cleanup() {
    exit_status=$?
    trap - EXIT HUP INT TERM
    if [ "$exit_status" != 0 ]; then
        if [ "$armed" = 1 ] && [ -d "$upgrade" ]; then
            if rollback_upgrade; then
                echo '升级未通过；已恢复原 APK 与服务状态。' >&2
            else
                echo "升级未通过且回退尚未完成。已保留记录：$upgrade；请检查后运行 sh install.sh --recover。" >&2
            fi
        elif [ -d "$network" ]; then
            recover_network || echo "首次网络设置尚需恢复：$network" >&2
        fi
    fi
    [ -z "$stage" ] || rm -rf -- "$stage"
    rm -f "$plan"
    exit "$exit_status"
}
trap cleanup EXIT
trap 'exit 129' HUP
trap 'exit 130' INT
trap 'exit 143' TERM
if [ "$mode" = recover ]; then
    if [ -d "$upgrade" ]; then rollback_upgrade || fail "回退未完成，保留记录：$upgrade";
    else recover_network || fail "首次安装恢复冲突：$network"; fi
    echo '恢复检查完成。'; exit 0
fi
if exists "$upgrade"; then fail '上次升级未完成。请先运行 sh install.sh --recover。'; fi
recover_network || fail "安装恢复冲突：$network"
set -- "$PWD"/*.apk
[ "$#" -eq 3 ] || fail '正式套装只包含 lansyra-backend、luci-app-ocserv-easy、ocserv 三个 APK。'
case "${1##*/} ${2##*/} ${3##*/}" in lansyra-backend-*.apk\ luci-app-ocserv-easy-*.apk\ ocserv-*.apk) ;; *) fail '套装 APK 文件名错误。' ;; esac
for package in "$@"; do [ -f "$package" ] && [ ! -L "$package" ] || fail '缺少套装 APK。'; done
fresh=0
if [ -f "$pending" ] || { ! apk info -e ocserv >/dev/null 2>&1 && [ ! -e /etc/config/ocserv ]; }; then fresh=1; fi
boot=enable
was_running=0
if [ "$fresh" = 0 ]; then
    [ -n "$previous" ] || fail '原地升级须使用 --rollback-dir 提供与已安装版本完全匹配的原 APK。'
    (cd "$previous" && sha256sum -c SHA256SUMS >/dev/null) || fail '回退套装校验失败。'
    local_apk luci-app-ocserv-easy "$previous"/luci-app-ocserv-easy-*.apk && local_apk ocserv "$previous"/ocserv-*.apk || fail '回退包与已安装的版本不一致。'
    if apk info -e lansyra-backend >/dev/null 2>&1; then
        local_apk lansyra-backend "$previous"/lansyra-backend-*.apk || fail '回退 C 后端版本不一致。'
    fi
    if status; then was_running=1; fi
    boot=disable; if run 10 "$init" enabled; then boot=enable; fi
fi
apk update
check_apk_plan "$@" || fail '安装计划未通过。'
backup=$(mktemp -d /root/lansyra-before-install-XXXXXX)
for name in ocserv firewall dhcp openclash nikki momo; do
    [ ! -f "/etc/config/$name" ] || cp -p "/etc/config/$name" "$backup/$name.uci"
done
[ ! -d /etc/ocserv ] || cp -pR /etc/ocserv "$backup/ocserv"
mkdir -p /etc/ocserv
if [ "$fresh" = 1 ]; then
    printf '%s\n' 'Lansyra native network initialization pending' > "$pending"
    sync
else
    stage=$(mktemp -d /etc/ocserv/.upgrade-XXXXXX)
    printf '1\n' > "$stage/format"
    printf '%s\n' "$backup" > "$stage/backup"
    printf '%s\n' "$boot" > "$stage/boot"
    printf '%s\n' "$was_running" > "$stage/running"
    guard_boot=disable; if [ -x "$guard" ] && run 10 "$guard" enabled; then guard_boot=enable; fi
    printf '%s\n' "$guard_boot" > "$stage/guard"
    cp -p "$previous"/ocserv-*.apk "$previous"/luci-app-ocserv-easy-*.apk "$stage/"
    if apk info -e lansyra-backend >/dev/null 2>&1; then cp -p "$previous"/lansyra-backend-*.apk "$stage/"; else : > "$stage/legacy"; fi
    (cd "$stage" && sha256sum ./*.apk > SHA256SUMS)
    check_apk_plan --no-network "$stage"/*.apk || fail '当前设备不能离线安装回退 APK。'
    sync
    mv "$stage" "$upgrade"; stage=''; armed=1
    sync
    if [ -f "$upgrade/legacy" ]; then
        # Keep only the old VPN package's dependencies until rollback is no
        # longer needed. Never bootstrap or use Lua in the new installer.
        apk add --no-network --virtual "$pin" lua libuci-lua luci-lib-nixio luci-lib-jsonc luci-compat
    fi
    run 15 "$init" disable
    if [ "$was_running" = 1 ]; then run 45 "$init" stop && wait_state 0 || fail '无法停止原 ocserv。'; fi
    if [ -x "$guard" ]; then run 15 "$guard" disable; run 160 "$guard" stop; fi
fi
apk add --allow-untrusted "$@"
local_apk lansyra-backend "$1" && local_apk luci-app-ocserv-easy "$2" && local_apk ocserv "$3" || fail 'APK 安装版本核对失败。'
/usr/libexec/lansyra-backend --version
[ "$fresh" = 1 ] || cmp -s /etc/config/ocserv "$backup/ocserv.uci" || fail '升级期间 ocserv UCI 文件发生变化，未覆盖。'
run 60 "$init" initcerts
run 45 /usr/libexec/ocserv-render
if [ "$fresh" = 1 ]; then
    mkdir -m 700 "$network"
    printf '1\n' > "$network/format"
    cp -p /etc/config/firewall "$network/before"
    /usr/libexec/lansyra-backend install-network "$network/before" "$network/after"
    : > "$network/prepared"; sync
    "$helper" replace "$network/after" /etc/config/firewall "$network/before"
    run 30 /sbin/fw4 check
    run 30 /etc/init.d/firewall reload
fi
set_vpn_state "$boot" "$was_running" || fail '无法恢复 ocserv 的原运行状态。'
run 15 "$guard" enable
run 30 "$guard" restart
run 20 /etc/init.d/rpcd restart
if [ "$fresh" = 1 ]; then
    : > "$network/complete"; sync
    recover_network || fail "首次防火墙初始化未完成：$network"
else
    mv "$upgrade" "$backup/previous-apks"; armed=0; sync
    drop_pin || echo "原版本回退辅助依赖未清理，可检查后运行 apk del $pin。" >&2
fi
echo "Lansyra C 后端安装完成。备份：$backup。请重新登录 LuCI。"
