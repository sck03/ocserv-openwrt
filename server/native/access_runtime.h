/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LANSYRA_ACCESS_RUNTIME_H
#define LANSYRA_ACCESS_RUNTIME_H
#include "session_store.h"
typedef struct {
    const char *root;
    int (*execute)(const char *const [],unsigned,Text *,void *);
    bool (*load)(J **,J **,J **,void *,Error *);
    unsigned (*ifindex)(const char *,void *);
    void *context;
} AccessRuntime;
bool access_topology_read(J *,J *,J *,char[16],char[16],Error *);
bool access_handle(AccessRuntime *,J *,Error *);
bool access_remove_user(AccessRuntime *,const char *,Error *);
bool access_stop_runtime(AccessRuntime *,Error *);
bool access_prepare(Error *);
bool access_cleanup(Error *);
bool access_revoke(const char *,Error *);
bool access_event(Error *);
bool access_stop(Error *);
bool access_topology(J *,char[16],char[16],Error *);
bool access_offload_supported(Error *);
#endif
