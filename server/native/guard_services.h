/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LANSYRA_GUARD_SERVICES_H
#define LANSYRA_GUARD_SERVICES_H
#include "runtime.h"

typedef enum { GUARD_RELOAD_APPLY, GUARD_RELOAD_RESTORE, GUARD_RELOAD_BOOT } GuardReload;
typedef struct {
    RuntimeRunner commands;
    void *context;
    bool (*proxy_ready)(const char *,bool,void *);
    bool (*vpn_running)(void *);
    uint64_t (*now_ms)(void *);
    void (*pause)(unsigned,void *);
    void (*invalidate_online)(void *);
} GuardServices;

/* Called only after the corresponding file/rules transition. This adapter
 * owns no journal or nft table and will not replay a failed init command. */
bool guard_reload_services(J *journal,GuardReload,const GuardServices *,Error *);
#endif
