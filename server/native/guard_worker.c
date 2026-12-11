/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "guard_worker.h"
#include <time.h>

static bool record(const char *root,const char *name,J *value,size_t limit,Error *error) {
    Text path={0}; text_format(&path,"%s/%s",root,name);
    bool ok=value ? file_json_write(path.data,value,limit,error) : file_remove(path.data,false,error);
    text_free(&path); return ok;
}
static bool checkpoint(const char *root,J *state,Error *error) {
    return guard_state_validate(state,error) && record(root,"state.json",state,GUARD_STATE_LIMIT,error);
}
bool guard_queue_locked(const char *root,J *plan,Error *error) {
    if(!guard_state_validate(plan,error) || !field_eq(plan,"phase","queued")) return fail(error,"guard_state_invalid");
    J *existing=NULL;
    if(!guard_state_load(root,&existing,error)) return false;
    bool active=existing!=NULL; json_object_put(existing);
    if(active) return fail(error,"busy");
    return private_directory(root,error) && checkpoint(root,plan,error);
}
bool guard_control_locked(const char *root,GuardEvent event,uint64_t now,const char *peer,const char *token,Error *error) {
    if(event!=GUARD_CONFIRM && event!=GUARD_DISABLE) return fail(error,"bad_action");
    J *state=NULL; if(!guard_state_load(root,&state,error)) return false;
    if(!state) return event==GUARD_DISABLE || fail(error,"guard_confirmation_expired");
    bool ok=guard_transition(state,event,now,peer,token,error) && checkpoint(root,state,error);
    json_object_put(state); return ok;
}
static uint64_t now_at(const GuardWorker *worker) { return worker->now ? worker->now(worker->context) : monotonic_ms()/1000; }
static bool restored(const char *root,J *state,size_t preserved,Error *error) {
    if(preserved>4099) return fail(error,"guard_state_invalid");
    if(flag(state,"started") && !record(root,"last-backup.json",state,GUARD_STATE_LIMIT,error)) return false;
    time_t now=time(NULL); J *result=json_object_new_object(); put_bool(result,"restored",true);
    put_int(result,"preserved",(int64_t)preserved); put_int(result,"time",now>0 ? (int64_t)now : 0);
    const char *failure=guard_public_failure(string_value(member(state,"failure")));
    if(failure) put_string(result,"failure",failure);
    bool ok=record(root,"result.json",result,4096,error); json_object_put(result);
    return ok && record(root,"state.json",NULL,0,error);
}
static bool restore(const GuardWorker *worker,J *state,bool boot,const char *failure,Error *error) {
    put_string(state,"phase","restoring"); json_object_object_del(state,"token");
    if(failure) put_string(state,"failure",guard_public_failure(failure));
    if(!checkpoint(worker->root,state,error)) return false;
    size_t preserved=0;
    if((!flag(state,"started") || worker->restore(state,boot,&preserved,worker->context,error)) &&
       restored(worker->root,state,preserved,error)) return true;
    fail(error,"guard_worker_failed");
    if(!member(state,"failure")) put_string(state,"failure",guard_public_failure(error ? error->code : "guard_worker_failed"));
    put_string(state,"phase","recovery_failed");
    Error ignored={0}; (void)checkpoint(worker->root,state,&ignored);
    return false;
}
bool guard_work_locked(const GuardWorker *worker,bool boot,Error *error) {
    if(!worker || !worker->root || !worker->apply || !worker->restore) return fail(error,"guard_worker_failed");
    J *state=NULL; if(!guard_state_load(worker->root,&state,error)) return false;
    if(state && worker->accept && !worker->accept(state,worker->context,error)) { json_object_put(state); return false; }
    uint64_t now=now_at(worker); GuardWork next=guard_next_work(state,now,boot,error); bool ok=true;
    if(next==GUARD_APPLY) {
        Error stage={0};
        if((worker->prepare && !worker->prepare(state,worker->context,&stage)) ||
            !guard_transition(state,GUARD_START,now_at(worker),NULL,NULL,&stage)) {
            /* Before START there is nothing on disk or in the running
             * services to undo, including when preparation uses the deadline. */
            ok=restore(worker,state,false,stage.code ? stage.code : "guard_worker_failed",error);
        } else {
            ok=checkpoint(worker->root,state,error);
            if(ok && (!worker->apply(state,worker->context,&stage) || !guard_transition(state,GUARD_APPLIED,now_at(worker),NULL,NULL,&stage) ||
                !checkpoint(worker->root,state,&stage))) {
                ok=restore(worker,state,false,stage.code ? stage.code : "guard_worker_failed",error);
            }
        }
    } else if(next==GUARD_RESTORE) {
        const char *failure=NULL;
        if(!boot && (field_eq(state,"phase","pending") || field_eq(state,"phase","queued"))) failure="guard_confirmation_expired";
        else if(field_eq(state,"phase","applying")) failure="guard_worker_failed";
        ok=restore(worker,state,boot,failure,error);
    }
    json_object_put(state); return ok;
}
