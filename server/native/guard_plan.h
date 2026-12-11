/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LANSYRA_GUARD_PLAN_H
#define LANSYRA_GUARD_PLAN_H
#include "guard_preflight.h"

typedef struct {
    Config *uci;
    J *before; /* Raw config snapshots loaded into this private cursor. */
    File local,rule_template,proxy_template;
    const char *nft_owner; /* Native activation only; legacy fixtures are unmarked. */
    bool rule_exists,was_running;
} GuardPlanSource;

/* Build a queued v5-compatible journal and candidate files in memory. The
 * caller must acquire the shared lease and recheck the exact input files
 * before any persist/apply step. */
J *guard_make_plan(const GuardPlanSource *,const GuardInfo *,const char *token,uint64_t now,Error *);
#endif
