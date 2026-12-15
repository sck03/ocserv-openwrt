/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LANSYRA_SETTINGS_ACTION_H
#define LANSYRA_SETTINGS_ACTION_H
#include "backend.h"
#include "proxy_config.h"
J *settings_proposed(J *,J *,J *,J *);
void settings_impact_token(Snapshot *,bool,bool,bool,J *,J *,J *,const File [MANAGED_PROXY_COUNT],J *,char [25]);
/* Commit repair data to an already open transaction; caller reloads or rolls back. */
bool settings_commit_firewall_repair(Snapshot *,J *,J *flow,const char *changed_url,Error *);
#endif
