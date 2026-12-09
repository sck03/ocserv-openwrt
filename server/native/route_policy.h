/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LANSYRA_ROUTE_POLICY_H
#define LANSYRA_ROUTE_POLICY_H
#include "policy.h"
bool device_valid(const char *);
J *route_spec(J *,const char *,const char *,Error *);
J *route_entries(J *,Error *);
char *route_key(J *,bool);
J *routes_owned(J *,J *,J *,Error *);
bool routes_preemptions(J *,Error *);
#endif
