/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LANSYRA_GUARD_CHECKS_H
#define LANSYRA_GUARD_CHECKS_H
#include "guard_files.h"
#include "runtime.h"

typedef struct {
    const char *scratch_root; /* Trusted private directory; defaults to WORK_ROOT. */
    RuntimeRunner *commands;
    int (*firewall_check)(const char *candidate_uci,const char *candidate_rules_dir,void *);
    void *context;
} GuardChecks;

/* Checks a still-unpublished plan. No config paths or service state are
 * changed; all candidate files live in a private, temporary directory. */
bool guard_check_candidates(const GuardStage *,const File *template,const GuardChecks *,Error *);
#endif
