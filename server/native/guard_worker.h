/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LANSYRA_GUARD_WORKER_H
#define LANSYRA_GUARD_WORKER_H
#include "guard_state.h"

typedef struct {
    const char *root;
    void *context;
    uint64_t (*now)(void *); /* Monotonic seconds, defaults to the system clock. */
    bool (*accept)(J *,void *,Error *); /* Optional; rejects foreign records before any checkpoint. */
    bool (*prepare)(J *,void *,Error *); /* Optional; no persistent writes or service changes. */
    bool (*apply)(J *,void *,Error *);
    bool (*restore)(J *,bool boot,size_t *preserved,void *,Error *);
} GuardWorker;

/* All callers hold the shared management lease. Callbacks must treat the
 * journal as immutable. Restore must be idempotent across crashes. */
bool guard_queue_locked(const char *root,J *plan,Error *);
bool guard_control_locked(const char *root,GuardEvent,uint64_t now,const char *trusted_peer,const char *token,Error *);
/* Processes one transition without waiting for UI confirmation. Failed apply
 * is handled if restoration succeeds. Failed restore needs an explicit disable
 * or boot recovery; a normal worker wakeup will not re-run its commands. */
bool guard_work_locked(const GuardWorker *,bool boot,Error *);
#endif
