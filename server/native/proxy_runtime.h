/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LANSYRA_PROXY_RUNTIME_H
#define LANSYRA_PROXY_RUNTIME_H
#include "proxy_config.h"

typedef struct {
    void *context;
    bool (*installed)(const char *,void *);
    J *(*service_list)(const char *,void *);
    int (*command)(const char *const *,Text *,void *);
    const char *proc_net;
} ProxyProbe;

/* Optional probe substitutes read-only inputs in tests. NULL uses OpenWrt. */
J *proxy_diagnostics(Config *,J *,const ProxyProbe *,Error *);
const ProxyProvider *proxy_select_live(Config *,const ProxyProbe *,Error *);
const ProxyProvider *proxy_detect_live(Config *,const ProxyProbe *,Error *);
bool proxy_process_running(J *,const char *);
bool proxy_target_ports(J *,const char *,unsigned *,size_t,size_t *);
bool proxy_proc_port_line(const char *,unsigned *,char[3]);
#endif
