/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LANSYRA_ROUTE_RUNTIME_H
#define LANSYRA_ROUTE_RUNTIME_H
#include "route_policy.h"
#include "system.h"
typedef struct {
    const char *state_path;
    int (*execute)(const char *const [],unsigned,Text *,void *);
    bool (*gate)(void *,Error *);
    void *context;
} RouteRuntime;
/* The access lease is held across observations, gating and mutations. */
bool routes_apply(RouteRuntime *,J *,const char *,const char *,Error *);
bool routes_clear(RouteRuntime *,Error *);
#endif
