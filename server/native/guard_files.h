/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LANSYRA_GUARD_FILES_H
#define LANSYRA_GUARD_FILES_H
#include "guard_state.h"

typedef struct { char *path; File before,after; bool changed; } GuardFileChange;
typedef struct {
    GuardFileChange files[GUARD_PACKAGE_COUNT+3];
    size_t count,preserved,prefix_length;
    bool valid;
} GuardStage;

/* Prepare all candidates without persistent writes. prefix is trusted and is
 * NULL on OpenWrt; tests can remap the exact allowlisted paths to a temp root. */
bool guard_stage_build(GuardStage *empty,J *state,const char *prefix,bool restore,Error *);
/* Borrow a candidate for one of the staged canonical paths before commit. */
const File *guard_stage_candidate(const GuardStage *,const char *canonical_path);
void guard_stage_free(GuardStage *);
/* Requires the management lease and a durable applying/restoring checkpoint.
 * A partial commit is recovered by re-planning against that checkpoint. */
bool guard_stage_commit(GuardStage *,Error *);
#endif
