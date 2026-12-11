/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LANSYRA_PATHS_H
#define LANSYRA_PATHS_H
#define WORK_ROOT "/var/run/ocserv-easy"
#define MANAGEMENT_LOCK WORK_ROOT "/lock"
#define ACCESS_ROOT "/var/run/ocserv-access"
#define USER_ROOT "/var/etc/ocserv-users"
#define ACCESS_RULES_FILE "/var/etc/ocserv-access.nft"
#define TRANSACTION_ROOT "/etc/ocserv/easy-transaction"
#define GUARD_ROOT "/etc/ocserv/easy-guard"
#define INSTALL_PENDING "/etc/ocserv/easy-install-pending"
#define INSTALL_NETWORK "/etc/ocserv/easy-install-network"
#define UPGRADE_PENDING "/etc/ocserv/easy-upgrade-pending"
#define UNINSTALL_PENDING "/etc/lansyra-uninstall"
#endif
