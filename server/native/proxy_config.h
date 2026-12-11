/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LANSYRA_PROXY_CONFIG_H
#define LANSYRA_PROXY_CONFIG_H
#include "network_config.h"
typedef bool (*FileReader)(const char *,size_t,File *,void *,Error *);
enum { MANAGED_PROXY_COUNT=3, PROXY_COUNT=7 };
typedef struct { const char *name,*label,*enabled_option,*table,*dns,*redirect,*tproxy,*ingress; } ProxyProvider;
extern const ProxyProvider proxy_providers[PROXY_COUNT];
const ProxyProvider *proxy_provider(const char *);
const char *proxy_select(Config *,J *,Error *);
char *proxy_template(const char *,bool,Error *);
J *proxy_plan(Config *,J *,FileReader,void *,Error *);
/* Plan removal for one provider already imported into a private context. */
J *proxy_restore_plan(Config *,const ProxyProvider *,FileReader,void *,Error *);
bool proxy_matches(Config *,J *);
bool proxy_apply(Config *,J *,Error *);
#endif
