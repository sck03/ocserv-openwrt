/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LANSYRA_GUARD_OWNERSHIP_H
#define LANSYRA_GUARD_OWNERSHIP_H
#include "config.h"

typedef enum { GUARD_KEEP, GUARD_REPLACE, GUARD_PRESERVE, GUARD_CONFLICT } GuardChange;

/* Stage only. On failure discard the private cursor; the system's UCI files
 * are never written. The caller must still preflight and commit atomically. */
bool guard_merge_config(Config *,J *,const char *package,bool restore,size_t *changed,size_t *preserved,Error *);
/* A REPLACE result borrows the replacement bytes from the validated journal
 * record; a missing replacement means an owned file should be removed. */
GuardChange guard_file_change(const File *,J *record,bool restore,File *replacement);
#endif
