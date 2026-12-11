/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LANSYRA_PROXY_LIFECYCLE_H
#define LANSYRA_PROXY_LIFECYCLE_H
#include "proxy_config.h"

/* Applies the desired normal-mode ingress to a private, imported UCI cursor. */
bool proxy_ingress_config(Config *,const ProxyProvider *,const Pool *,const char *ipv6,bool *changed,Error *);
/* Root-only service event, never called synchronously from HTTP. */
bool proxy_lifecycle_sync(Error *);
#endif
