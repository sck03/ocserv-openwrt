/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LANSYRA_GUARD_RUNTIME_H
#define LANSYRA_GUARD_RUNTIME_H
#include "backend.h"

/* Caller holds the management lease and has verified the client's ACL. The
 * peer argument is trusted transport metadata, not part of request. */
J *guard_action_locked(Snapshot *,J *request,const char *peer,Error *);
/* One reconciliation under the shared lease. The supervisor is responsible
 * for wakeups, confirmation deadlines and invocation before fw4 at boot. */
bool guard_runtime_step(bool boot,Error *);
#endif
