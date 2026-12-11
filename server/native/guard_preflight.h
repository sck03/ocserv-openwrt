/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LANSYRA_GUARD_PREFLIGHT_H
#define LANSYRA_GUARD_PREFLIGHT_H
#include "backend.h"
#include "proxy_config.h"

typedef struct {
    Pool pool,proxy_pool;
    char lan[16],admin[16],device[16],lan_network[16],lan_mask[16],dns[16];
    unsigned tcp,udp,management[256];
    size_t management_count;
    bool accounts,udp_enabled;
    const ProxyProvider *proxy;
} GuardInfo;

/* netifd's single interface dump distinguishes an absent WAN from a failed
 * WAN query. Only the authenticated transport provides the peer address. */
bool guard_parameters(J *settings,J *interfaces,J *http,J *ssh,const char *trusted_peer,GuardInfo *,Error *);
bool guard_preflight(Snapshot *,const char *trusted_peer,GuardInfo *,Error *);
#endif
