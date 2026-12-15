/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LANSYRA_NETWORK_CONFIG_H
#define LANSYRA_NETWORK_CONFIG_H
#include "config.h"
J *offloading_plan(Config *,bool,Error *);
J *offloading_status(Config *,bool);
bool offloading_apply(Config *,J *,Error *);
bool firewall_matches(Config *,J *,J *flow,Error *);
/* Applying managed rules can also change the restore records in ocserv UCI. */
bool firewall_apply(Config *,J *,J *flow,bool *records_changed,Error *);
bool section_equal(J *,J *);
#endif
