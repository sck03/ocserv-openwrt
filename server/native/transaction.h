/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LANSYRA_TRANSACTION_H
#define LANSYRA_TRANSACTION_H
#include "backend.h"
typedef struct {
    bool (*service_command)(const char *,unsigned,const char *,Error *,void *);
    bool (*service_wait)(bool,const char *,Error *,void *);
    bool (*access_prepare)(Error *,void *);
    bool (*firewall_check)(Error *,void *);
    bool (*proxy_enabled)(const char *,void *);
    bool (*proxy_ready)(const char *,void *);
    void (*invalidate_online)(void *);
    void *context;
} TransactionHooks;
bool transaction_begin_at(Snapshot *,bool,bool,const char *,const char *,Error *);
bool transaction_begin_checked_at(Snapshot *,bool,bool,const char *,const char *,Error *);
bool transaction_begin_checked(Snapshot *,bool,bool,Error *);
bool transaction_abort_with_hooks(Snapshot *,const TransactionHooks *,Error *);
bool transaction_abort(Snapshot *,Error *);
bool transaction_finish_with_hooks(Snapshot *,const TransactionHooks *,Error *);
bool transaction_finish(Snapshot *,Error *);
bool transaction_commit_config(Snapshot *,const char *,const File *,Error *);
bool transaction_mark_service_at(Snapshot *,void (*)(void *),void *,Error *);
bool transaction_mark_service(Snapshot *,Error *);
bool transaction_recover_journal(Journal *,bool,const TransactionHooks *,Error *);
#endif
