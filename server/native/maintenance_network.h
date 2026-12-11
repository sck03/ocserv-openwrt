/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LANSYRA_MAINTENANCE_NETWORK_H
#define LANSYRA_MAINTENANCE_NETWORK_H
#include "config.h"

/* Candidate generation only; these functions never publish live UCI. */
bool install_firewall_plan(const File *,const File *,File *,Error *);
bool install_network_stage(const char *,const char *,Error *);
bool uninstall_network_stage(const char *,Error *);
bool maintenance_state_clear(Error *);
bool maintenance_can_start(bool,Error *);
#endif
