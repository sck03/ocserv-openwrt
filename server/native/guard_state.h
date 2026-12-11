/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LANSYRA_GUARD_STATE_H
#define LANSYRA_GUARD_STATE_H
#include "system.h"

#define GUARD_ROOT "/etc/ocserv/easy-guard"
#define GUARD_RULE_FILE GUARD_ROOT "/guard.nft"
#define GUARD_STATE_FILE GUARD_ROOT "/state.json"
#define GUARD_LOCAL_FILE "/etc/ocserv/ocserv.conf.local"
#define GUARD_STATE_LIMIT ((size_t)2097152)
enum { GUARD_PACKAGE_COUNT=6 };
extern const char *const guard_packages[GUARD_PACKAGE_COUNT];

typedef enum { GUARD_START, GUARD_APPLIED, GUARD_CONFIRM, GUARD_DISABLE } GuardEvent;
typedef enum { GUARD_IDLE, GUARD_WAIT, GUARD_APPLY, GUARD_RESTORE } GuardWork;

bool guard_state_validate(J *,Error *);
bool guard_state_load(const char *root,J **state,Error *);
const char *guard_public_failure(const char *);
/* Pure transitions; the future worker must serialize and persist them before
 * acting. trusted_peer is transport metadata, never part of an RPC payload. */
bool guard_transition(J *,GuardEvent,uint64_t now,const char *trusted_peer,const char *token,Error *);
GuardWork guard_next_work(J *,uint64_t now,bool boot,Error *);
/* Reads legacy journals without modifying them. No live eligibility check. */
J *guard_saved_status(const char *root,const char *trusted_peer,uint64_t now,bool include_last);
#endif
