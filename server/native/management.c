/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "backend.h"
#include "guard_runtime.h"
#include "guard_state.h"
#include "maintenance_network.h"
#include "proxy_config.h"
#include "service.h"
#include <errno.h>
#include <sys/stat.h>

static bool guard_clear(Error *error) {
    struct stat state;
    if(!lstat(GUARD_STATE_FILE,&state)) return fail(error,"guard_settings_locked");
    return errno==ENOENT || fail(error,"guard_state_invalid");
}
static void invalidate(void *context) { (void)context; online_invalidate(); }
static J *effect(const char *name) { J *out=json_object_new_object(); put_string(out,"effect",name); return out; }

/* Internal use-case boundary. Network adapters must authenticate and enforce
 * per-package write ACLs before calling it. Only lock contention before any
 * work yields busy, so background workers can retry that one error safely. */
J *backend_action(J *request,const char *admin,Error *error) {
    const char *action=string_value(member(request,"action"));
    if(!action) { fail(error,"bad_request"); return NULL; }
    bool settings=str_eq(action,"settings") || str_eq(action,"settings_plan"),
        account=str_eq(action,"save_user") || str_eq(action,"delete_user"),service=str_eq(action,"service"),
        certs=str_eq(action,"initcerts"),profile=str_eq(action,"client_profile"),disconnect=str_eq(action,"disconnect"),guard=str_eq(action,"guard");
    if(!settings && !account && !service && !certs && !profile && !disconnect && !guard) { fail(error,"bad_action"); return NULL; }
    int lock=lease_acquire(WORK_ROOT "/lock",1,0,error); if(lock<0) return NULL;
    Snapshot snapshot={0}; J *result=NULL; char version[64];
    if(!maintenance_state_clear(error) || !transaction_recover(false,error) || !snapshot_open(&snapshot,error)) goto done;
    if(!field_eq(request,"revision",snapshot.revision)) { fail(error,"stale_revision"); goto done; }
    if(!service_version(version,error)) goto done;
    if(!service_version_supported(version)) { fail(error,"upgrade_required"); goto done; }
    if(!config_pending("ocserv",error)) goto done;
    if(settings) {
        if(!config_pending("firewall",error)) goto done;
        for(size_t i=0;i<MANAGED_PROXY_COUNT;i++) if(!config_pending(proxy_providers[i].name,error)) goto done;
        if(guard_clear(error)) result=settings_action(&snapshot,request,error);
    } else if(guard) result=guard_action_locked(&snapshot,request,admin,error);
    else if(account) result=account_action(&snapshot,request,error);
    else if(profile) result=distribution_save(&snapshot,request,error);
    else if(certs) { if(service_certificates(error)) result=effect("certificates_initialized"); }
    else if(service) result=service_action_at(NULL,request,invalidate,error);
    else if(disconnect) {
        const char *id=string_value(member(request,"id")); uint64_t number;
        if(!decimal(id,2147483647u,&number) || !number) fail(error,"bad_request");
        else {
            online_invalidate();
            if(occtl_disconnect(id,error)) result=effect("disconnected");
        }
    }
done:
    snapshot_close(&snapshot); lease_release(lock);
    if(!result && !guard && str_eq(error->code,"busy")) error->code="action_failed";
    return result;
}
