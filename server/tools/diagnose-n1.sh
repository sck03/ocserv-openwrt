#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Read-only system facts; the C backend owns all project diagnostics.
set -eu
if [ "$(id -u)" != 0 ]; then
    echo 'Run this diagnostic from the router root SSH session.' >&2
    exit 1
fi
printf '%s\n' 'Device / firmware:'
ubus call system board || :
printf '\n%s\n' 'OpenWrt APK architecture / versions:'
if [ -s /etc/apk/arch ]; then sed -n '1p' /etc/apk/arch; fi
apk --print-arch
apk info -v ocserv luci-app-ocserv-easy lansyra-backend musl libgnutls kmod-tun 2>/dev/null || :
printf '\n%s\n' 'Kernel / TUN / configuration file permissions (no contents):'
uname -r
ls -ld /dev/net/tun /etc/config/ocserv /var/etc/ocpasswd 2>/dev/null || :
printf '\n%s\n' 'C management and proxy health (no passwords, subscriptions or account names):'
if [ ! -x /usr/libexec/lansyra-backend ]; then
    echo 'The production lansyra-backend APK is not installed.' >&2
    exit 1
fi
exec /usr/libexec/lansyra-backend diagnose
