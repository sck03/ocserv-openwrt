/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LANSYRA_SETTINGS_ACTION_H
#define LANSYRA_SETTINGS_ACTION_H
#include "backend.h"
J *settings_proposed(J *,J *,J *,J *);
void settings_impact_token(Snapshot *,bool,bool,bool,J *,J *,J *,const File [3],J *,char [25]);
#endif
