/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "guard_runtime.h"
#include "maintenance_network.h"
#include "guard_checks.h"
#include "guard_log.h"
#include "guard_nft.h"
#include "guard_plan.h"
#include "guard_services.h"
#include "guard_watch.h"
#include "guard_worker.h"
#include <string.h>

typedef struct { GuardStage stage; Snapshot snapshot; } GuardJob;

static bool pending(bool applying,Error *error) {
    for(size_t i=0;i<GUARD_PACKAGE_COUNT;i++) if(!config_pending(guard_packages[i],error)) return false;
    return !applying || (config_pending("network",error) && config_pending("uhttpd",error) && config_pending("dropbear",error));
}
static bool load_group(Snapshot *snapshot,J *before,Error *error) {
    for(size_t i=0;i<GUARD_PACKAGE_COUNT;i++) {
        const char *package=guard_packages[i];
        const File *source=&snapshot->source;
        File own={0}; Text path={0}; bool ok=true;
        if(str_eq(package,"firewall")) source=&snapshot->firewall;
        else if(!str_eq(package,"ocserv")) {
            source=&own; text_format(&path,"/etc/config/%s",package);
            ok=file_read(path.data,FILE_LIMIT,&own,error) && config_import(&snapshot->uci,package,&own,error);
        }
        if(ok && source->exists && memchr(source->data,0,source->length)) ok=fail(error,"guard_state_invalid");
        if(ok) json_object_object_add(before,package,source->exists ?
            json_object_new_string_len(source->data,(int)source->length) : json_object_new_boolean(false));
        text_free(&path); file_free(&own);
        if(!ok) return false;
    }
    return true;
}
static J *plan(Snapshot *snapshot,const char *peer,const char *token,const char *owner,uint64_t now,Error *error) {
    GuardInfo info={0}; File rule={0};
    GuardPlanSource source={.uci=&snapshot->uci,.before=json_object_new_object(),.local=snapshot->extra,.nft_owner=owner};
    J *next=NULL;
    if(load_group(snapshot,source.before,error) && guard_preflight(snapshot,peer,&info,error) &&
       file_read(GUARD_RULE_FILE,FILE_LIMIT,&rule,error) &&
       file_read("/usr/share/ocserv-easy/guard.nft.in",FILE_LIMIT,&source.rule_template,error)) {
        source.rule_exists=rule.exists;
        source.was_running=service_running();
        const char *proxy_template=!info.accounts && info.proxy->ingress ?
            (str_eq(info.proxy->name,"nikki") ? "/etc/nikki/ucode/hijack.ut" : "/etc/momo/ucode/hijack.ut") : NULL;
        if((!proxy_template || file_read(proxy_template,FILE_LIMIT,&source.proxy_template,error)) && snapshot_current(snapshot,error))
            next=guard_make_plan(&source,&info,token,now,error);
    }
    file_free(&rule); file_free(&source.rule_template); file_free(&source.proxy_template); json_object_put(source.before);
    return next;
}
static const char *owner(J *state) { return string_value(member(state,"nft_owner")); }
static bool accept(J *state,void *context,Error *error) {
    (void)context;
    /* Legacy Lua journals are readable but never rewritten or adopted. */
    return owner(state)!=NULL || fail(error,"guard_state_invalid");
}
static bool prepare(J *state,void *context,Error *error) {
    GuardJob *job=context;
    if(!pending(true,error) || !guard_nft_available(NULL,error) || !snapshot_open(&job->snapshot,error)) return false;
    const char *peer=string_value(member(member(state,"info"),"admin"));
    J *fresh=plan(&job->snapshot,peer,string_value(member(state,"token")),owner(state),monotonic_ms()/1000,error);
    const char *const keys[]={"before","ops","files","info"};
    bool ok=fresh!=NULL;
    for(size_t i=0;ok && i<sizeof(keys)/sizeof(keys[0]);i++)
        if(!json_object_equal(member(state,keys[i]),member(fresh,keys[i]))) ok=fail(error,"stale_revision");
    json_object_put(fresh);
    return ok && guard_stage_build(&job->stage,state,NULL,false,error) &&
        guard_check_candidates(&job->stage,&job->snapshot.template,NULL,error);
}
static bool apply(J *state,void *context,Error *error) {
    GuardJob *job=context;
    guard_log_event("apply","start");
    bool ok=pending(true,error) && snapshot_current(&job->snapshot,error) && guard_nft_claim(NULL,owner(state),error) &&
        guard_stage_commit(&job->stage,error) && guard_reload_services(state,GUARD_RELOAD_APPLY,NULL,error) &&
        guard_nft_verify(NULL,owner(state),error);
    guard_log_event(ok ? "apply" : "operation_failed",ok ? "pending" : error->code);
    return ok;
}
static bool restored_firewall(const GuardStage *stage,Error *error) {
    const File *candidate=guard_stage_candidate(stage,"/etc/config/firewall");
    if(!candidate || !candidate->exists) return fail(error,"guard_firewall_failed");
    Config config={0}; bool ok=config_open(&config,error) && config_import(&config,"firewall",candidate,error);
    if(ok) {
        J *includes=config_sections(&config,"firewall","include");
        for(size_t i=0;i<json_object_array_length(includes);i++) {
            J *row=json_object_array_get_idx(includes,i);
            if(field_eq(row,"path",GUARD_RULE_FILE)) { ok=fail(error,"guard_section_conflict"); break; }
        }
        json_object_put(includes);
    }
    config_close(&config); return ok;
}
static bool restore(J *state,bool boot,size_t *preserved,void *context,Error *error) {
    GuardJob *job=context;
    guard_log_event("restore",boot ? "boot" : "start");
    guard_stage_free(&job->stage);
    bool ok=pending(false,error) && guard_stage_build(&job->stage,state,NULL,true,error) &&
        restored_firewall(&job->stage,error) && guard_stage_commit(&job->stage,error) && guard_nft_remove(NULL,owner(state),error);
    if(ok) {
        *preserved=job->stage.preserved;
        ok=guard_reload_services(state,boot ? GUARD_RELOAD_BOOT : GUARD_RELOAD_RESTORE,NULL,error);
    }
    guard_log_event(ok ? "restore" : "restore_failed",ok ? "completed" : error->code);
    return ok;
}
bool guard_runtime_step(bool boot,Error *error) {
    int lock=lease_acquire(WORK_ROOT "/lock",boot ? 100 : 1,100,error);
    if(lock<0) return false;
    GuardJob job={0}; const GuardWorker worker={.root=GUARD_ROOT,.context=&job,.accept=accept,.prepare=prepare,.apply=apply,.restore=restore};
    bool ok=maintenance_state_clear(error) && transaction_recover(boot,error) && guard_work_locked(&worker,boot,error);
    guard_stage_free(&job.stage); snapshot_close(&job.snapshot); lease_release(lock);
    return ok;
}
J *guard_action_locked(Snapshot *snapshot,J *request,const char *peer,Error *error) {
    const char *command=string_value(member(request,"command")),*effect=NULL;
    uint64_t now=monotonic_ms()/1000;
    if(!ipv4(peer,NULL)) { fail(error,"guard_admin_not_lan"); return NULL; }
    J *active=NULL;
    if(!guard_state_load(GUARD_ROOT,&active,error)) return NULL;
    bool exists=active!=NULL,owned=!exists || accept(active,NULL,error);
    json_object_put(active); if(!owned) return NULL;
    if(str_eq(command,"enable")) {
        if(exists) { fail(error,"busy"); return NULL; }
        if(!guard_watch_running()) { fail(error,"guard_worker_failed"); return NULL; }
        char token[33],marker[33];
        if(!pending(true,error) || !guard_nft_available(NULL,error) || !random_hex(token,16,error) || !random_hex(marker,16,error)) return NULL;
        J *queued=plan(snapshot,peer,token,marker,now,error);
        bool ok=queued && guard_queue_locked(GUARD_ROOT,queued,error);
        json_object_put(queued); if(!ok) return NULL;
        effect="guard_queued"; guard_log_event("request","enable");
    } else if(str_eq(command,"confirm")) {
        if(!guard_control_locked(GUARD_ROOT,GUARD_CONFIRM,now,peer,string_value(member(request,"token")),error)) return NULL;
        effect="guard_enabled"; guard_log_event("confirmation","enabled");
    } else if(str_eq(command,"disable")) {
        if(exists) {
            if(!guard_watch_running()) { fail(error,"guard_worker_failed"); return NULL; }
            if(!guard_control_locked(GUARD_ROOT,GUARD_DISABLE,now,peer,NULL,error)) return NULL;
            guard_log_event("request","disable");
        }
        effect=exists ? "guard_restoring" : "guard_disabled";
    } else { fail(error,"bad_action"); return NULL; }
    J *result=json_object_new_object(); put_string(result,"effect",effect); return result;
}
