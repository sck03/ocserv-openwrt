/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LANSYRA_BACKEND_H
#define LANSYRA_BACKEND_H
#include "config.h"
#include "journal.h"
#include "online.h"
#define API_VERSION 10
#define WORK_ROOT "/var/run/ocserv-easy"
#define ACCESS_ROOT "/var/run/ocserv-access"
#define USER_ROOT "/var/etc/ocserv-users"
typedef struct {
    Config uci;
    J *config,*users,*dns,*routes;
    File source,firewall,template,extra;
    char revision[25];
    Journal journal;
} Snapshot;
typedef struct { bool write,settings,guard; } BackendPermissions;
bool snapshot_open(Snapshot *,Error *);
bool snapshot_current(const Snapshot *,Error *);
void snapshot_close(Snapshot *);
char *snapshot_render(Snapshot *,Error *);
char *render_runtime_config(const File *template,const File *extra,J *config,J *dns,J *routes,const char *domain,Error *);
char *transaction_path(const char *,void *);
bool transaction_begin(Snapshot *,bool,bool,Error *);
bool transaction_commit(Snapshot *,const char *,const File *,Error *);
bool transaction_commit_from(Snapshot *,const char *,const File *,const File *,Error *);
bool transaction_recover(bool,Error *);
bool service_running(void);
bool service_wait(bool,const char *,Error *);
bool service_command(const char *,unsigned,const char *,Error *);
bool service_certificates(Error *);
bool runtime_start(Error *);
bool runtime_check(const char *,const char *,Error *);
J *bus_call(const char *,const char *,J *,unsigned,Error *);
bool proxy_ready(const char *,bool);
bool access_prepare(Error *);
bool access_stop(Error *);
bool access_cleanup(Error *);
bool access_revoke(const char *,Error *);
bool access_event(Error *);
bool access_topology(J *,char[16],char[16],Error *);
J *backend_action(J *,const char *,Error *);
/* trusted_peer comes only from a server-side HTTP transport, never request JSON. */
J *backend_query(const char *,J *,const BackendPermissions *,const char *trusted_peer,Error *);
J *settings_action(Snapshot *,J *,Error *);
J *account_action(Snapshot *,J *,Error *);
J *distribution_status(Snapshot *,Error *);
J *distribution_export(Snapshot *,J *,Error *);
J *distribution_save(Snapshot *,J *,Error *);
#endif
