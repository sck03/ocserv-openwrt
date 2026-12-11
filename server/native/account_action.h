/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LANSYRA_ACCOUNT_ACTION_H
#define LANSYRA_ACCOUNT_ACTION_H
#include "transaction.h"
typedef struct {
    bool (*running)(void *);
    bool (*terminate_supported)(void *);
    int (*terminate_user)(const char *,void *);
    bool (*sessions_absent)(const char *,void *);
    bool (*access_revoke)(const char *,Error *,void *);
    void (*invalidate_online)(void *);
    const TransactionHooks *recovery_hooks;
    const char *runtime_config,*password_path,*profile_root,*backup_root,*var_etc_path;
    void *context;
} AccountRuntime;
J *account_action_at(Snapshot *,J *,const AccountRuntime *,Error *);
#endif