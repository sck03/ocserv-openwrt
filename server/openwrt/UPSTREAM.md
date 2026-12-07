# ocserv 1.6.1 package recipe

The `ocserv/` directory is the OpenWrt packages feed recipe, including its UCI/procd integration.

- Source: https://github.com/openwrt/packages/tree/c7a47d583127961590dfd832c424441c6810952c/net/ocserv
- Retrieved: 2026-09-14
- Original feed recipe: ocserv 1.5.0-r1; maintained source and minimum version: 1.6.1-r1 (verified 2026-12-07).
- Official source: https://www.infradead.org/ocserv/download/ocserv-1.6.1.tar.xz
- Source archive SHA-256: `a4d9952852e6db7b2607af9187d34ce5559a4bf21873826a876a1c71ba6fa2af`
- License: GPL-2.0-or-later (upstream copyright notices retained).
- Build system: Meson. Maintained OpenWrt 25.12 APK targets are listed in [targets.json](targets.json), including armsr/armv8 for N1.

Local changes provide first-install certificate initialization, current VPN defaults, and explicit use of the firmware's existing TUN support. The APK does not depend on a stock `kmod-tun`; the installer checks `/dev/net/tun` before proceeding. Installation and configuration are documented in [OPENWRT-N1.md](../../docs/OPENWRT-N1.md).

The userspace package must match the firmware's libc and library ABI. SDK compilation does not validate installation or VPN traffic on the user's OPL v0.0.8 / `6.12.66-flippy-94+` N1.
