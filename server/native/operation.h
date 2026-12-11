/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LANSYRA_OPERATION_H
#define LANSYRA_OPERATION_H
#include "system.h"

typedef struct {
    const char *root;
    uint64_t (*clock)(void *);
    J *(*execute)(J *,Error *,void *);
    void *context;
} Operation;

/* owner is the authenticated RPC session, never a nested request field.
 * launch is true only after the new receipt has been committed and unlocked.
 * The caller asks procd to start one worker; never relaunch an existing receipt. */
J *operation_submit(const Operation *,J *request,const char *owner,bool *launch,Error *);
J *operation_status(const Operation *,const char *id,const char *owner,Error *);
bool operation_work(const Operation *,const char *id,Error *);
#endif
