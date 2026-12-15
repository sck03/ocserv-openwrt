/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "operation.h"
#include "backend.h"
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

enum { RECEIPTS=32, TTL=1800, QUEUE_TIMEOUT=30, RESULT_LIMIT=1024 };

static const char *root(const Operation *op) { return op && op->root ? op->root : WORK_ROOT; }
static char *path(const Operation *op,const char *file) {
    Text value={0}; text_format(&value,"%s/%s",root(op),file); return text_take(&value);
}
static uint64_t clock_now(const Operation *op) {
    if(op && op->clock) return op->clock(op->context);
#ifdef CLOCK_BOOTTIME
    struct timespec now;
    if(!clock_gettime(CLOCK_BOOTTIME,&now)) return (uint64_t)now.tv_sec;
#endif
    return monotonic_ms()/1000;
}
static bool hex_id(const char *value) {
    return value && strlen(value)==32 && strspn(value,"0123456789abcdef")==32;
}
static bool owner_valid(const char *owner) { return hex_id(owner) && strspn(owner,"0")!=32; }
static bool code_valid(const char *code) {
    return code && *code && strlen(code)<=64 && code[strspn(code,"abcdefghijklmnopqrstuvwxyz0123456789_")]==0;
}
static bool action_supported(J *request) {
    return field_eq(request,"action","settings") || field_eq(request,"action","initcerts") || field_eq(request,"action","service");
}
static bool integer(J *value,uint64_t max,uint64_t *number) {
    if(!json_object_is_type(value,json_type_int) || json_object_get_int64(value)<0) return false;
    uint64_t raw=json_object_get_uint64(value);
    if(raw>max) return false;
    if(number) *number=raw;
    return true;
}
static uint64_t number(J *object,const char *name) { return json_object_get_uint64(member(object,name)); }
static bool expired(uint64_t now,uint64_t then,unsigned ttl) { return now<then || now-then>ttl; }

static J *settings_capture(J *settings) {
    if(!json_object_is_type(settings,json_type_object)) return NULL;
    J *allowed=settings_defaults(),*out=json_object_new_object();
    json_object_object_foreach(settings,key,value) {
        if(!strcmp(key,"routes") && field_eq(settings,"route_mode","all")) {
            json_object_object_add(out,key,json_object_new_array());
            continue;
        }
        size_t limit=!strcmp(key,"routes") ? SETTINGS_ROUTE_LIMIT : !strcmp(key,"dns") ? SETTINGS_DNS_LIMIT : 0;
        if(limit) {
            if(!array_limit(value,limit)) goto invalid;
            for(size_t i=0;i<json_object_array_length(value);i++)
                if(!plain_text(string_value(json_object_array_get_idx(value,i)),100)) goto invalid;
        } else if((!member(allowed,key) && strcmp(key,"route_mode")) || !plain_text(string_value(value),512)) goto invalid;
        json_object_object_add(out,key,json_clone(value));
    }
    json_object_put(allowed); return out;
invalid:
    json_object_put(allowed); json_object_put(out); return NULL;
}
static J *request_capture(J *request,Error *error) {
    if(!action_supported(request)) { fail(error,"bad_request"); return NULL; }
    J *out=json_object_new_object();
    put_string(out,"action",string_value(member(request,"action")));
    const char *fields[]={"revision", "command", "impact_token"};
    for(size_t i=0;i<3;i++) {
        if((i==1 && !field_eq(request,"action","service")) || (i==2 && !field_eq(request,"action","settings"))) continue;
        J *source=member(request,fields[i]); if(!source) continue;
        const char *value=string_value(source);
        if(!plain_text(value,64)) goto invalid;
        put_string(out,fields[i],value);
    }
    J *confirm=member(request,"allow_restart");
    if(confirm && !field_eq(request,"action","initcerts")) {
        if(!json_object_is_type(confirm,json_type_boolean)) goto invalid;
        put_bool(out,"allow_restart",json_object_get_boolean(confirm));
    }
    if(field_eq(request,"action","settings")) {
        J *settings=settings_capture(member(request,"settings"));
        if(!settings) { json_object_put(out); fail(error,"invalid_settings"); return NULL; }
        json_object_object_add(out,"settings",settings);
    }
    return out;
invalid:
    json_object_put(out); fail(error,"bad_request"); return NULL;
}

/* /proc/<pid>/stat field 2 may itself contain spaces, newlines or ')'. */
static uint64_t identity(uint64_t pid) {
    if(!pid || pid>INT_MAX) return 0;
    char name[64]; snprintf(name,sizeof(name),"/proc/%llu/stat",(unsigned long long)pid);
    File file={0}; Error error={0}; uint64_t start=0;
    if(file_read(name,4096,&file,&error) && file.exists) {
        char *arg=strrchr(file.data,')');
        if(arg && arg[1]==' ' && arg[2] && arg[2]!='Z' && arg[2]!='X' && arg[3]==' ') {
            arg+=2;
            for(unsigned field=3;field<22 && arg;field++) {
                arg=strchr(arg,' ');
                if(arg) arg++;
            }
            char *end=arg ? strchr(arg,' ') : NULL;
            if(end) { *end=0; if(!decimal(arg,INT64_MAX,&start)) start=0; }
        }
    }
    file_free(&file); return start;
}
static bool worker_alive(J *receipt) {
    uint64_t time=number(receipt,"starttime");
    return time && time==identity(number(receipt,"pid"));
}
static bool interrupted(J *receipt,uint64_t now) {
    if(field_eq(receipt,"phase","queued")) return expired(now,number(receipt,"created"),QUEUE_TIMEOUT);
    return field_eq(receipt,"phase","running") && !worker_alive(receipt);
}
static bool result_valid(J *result) {
    if(!code_valid(string_value(member(result,"effect")))) return false;
    const char *json=json_object_to_json_string_ext(result,JSON_C_TO_STRING_PLAIN);
    return json && strlen(json)<=RESULT_LIMIT;
}
static bool terminal(J *receipt) { return field_eq(receipt,"phase","succeeded") || field_eq(receipt,"phase","failed"); }
static bool receipt_valid(J *receipt,bool completed) {
    if(!hex_id(string_value(member(receipt,"id"))) || !owner_valid(string_value(member(receipt,"owner")))) return false;
    if(terminal(receipt)) {
        if(!integer(member(receipt,"finished"),INT64_MAX,NULL) || member(receipt,"request") || member(receipt,"pid") || member(receipt,"starttime")) return false;
        return field_eq(receipt,"phase","succeeded") ? result_valid(member(receipt,"result")) && !member(receipt,"error") :
            !member(receipt,"result") && code_valid(string_value(member(receipt,"error")));
    }
    if(completed || !integer(member(receipt,"created"),INT64_MAX,NULL) || member(receipt,"finished") || member(receipt,"result") || member(receipt,"error")) return false;
    if(field_eq(receipt,"phase","queued")) return !member(receipt,"pid") && !member(receipt,"starttime") && action_supported(member(receipt,"request"));
    return field_eq(receipt,"phase","running") && !member(receipt,"request") && integer(member(receipt,"pid"),INT_MAX,NULL) &&
        integer(member(receipt,"starttime"),INT64_MAX,NULL) && number(receipt,"pid")>0 && number(receipt,"starttime")>0;
}
static J *ledger_read(const Operation *op,Error *error) {
    char *file=path(op,"native-operation.json"); Error read_error={0};
    J *state=file_json_read(file,FILE_LIMIT,&read_error); free(file);
    if(!state && !read_error.code) {
        state=json_object_new_object(); put_int(state,"schema",1);
        json_object_object_add(state,"completed",json_object_new_array()); return state;
    }
    J *active=member(state,"active"),*done=member(state,"completed"); uint64_t schema;
    if(!integer(member(state,"schema"),1,&schema) || schema!=1 || !array_limit(done,RECEIPTS) || (active && !receipt_valid(active,false))) goto invalid;
    for(size_t i=0;i<json_object_array_length(done);i++) {
        J *receipt=json_object_array_get_idx(done,i);
        if(!receipt_valid(receipt,true)) goto invalid;
        const char *id=string_value(member(receipt,"id"));
        if(field_eq(active,"id",id)) goto invalid;
        for(size_t j=0;j<i;j++) if(field_eq(json_object_array_get_idx(done,j),"id",id)) goto invalid;
    }
    return state;
invalid:
    json_object_put(state); fail(error,"operation_state_invalid"); return NULL;
}
static bool ledger_write(const Operation *op,J *state,Error *error) {
    char *file=path(op,"native-operation.json"); bool ok=file_json_write(file,state,FILE_LIMIT,error); free(file); return ok;
}
static int ledger_lock(const Operation *op,unsigned attempts,Error *error) {
    char *file=path(op,"native-operation.lock"); int fd=lease_acquire(file,attempts,100,error); free(file); return fd;
}
static J *find(J *state,const char *id,uint64_t now) {
    J *active=member(state,"active"),*done=member(state,"completed");
    if(field_eq(active,"id",id) && (!terminal(active) || !expired(now,number(active,"finished"),TTL))) return active;
    for(size_t i=0;i<json_object_array_length(done);i++) {
        J *value=json_object_array_get_idx(done,i);
        if(field_eq(value,"id",id) && !expired(now,number(value,"finished"),TTL)) return value;
    }
    return NULL;
}
static J *view(J *receipt,uint64_t now) {
    J *out=json_object_new_object(); put_string(out,"id",string_value(member(receipt,"id")));
    if(interrupted(receipt,now)) {
        put_string(out,"phase","failed"); put_string(out,"error","operation_interrupted");
    } else {
        put_string(out,"phase",string_value(member(receipt,"phase")));
        const char *error=string_value(member(receipt,"error"));
        if(error) put_string(out,"error",error);
        if(member(receipt,"result")) json_object_object_add(out,"result",json_object_get(member(receipt,"result")));
    }
    return out;
}
static void trim(J *state,uint64_t now) {
    J *done=member(state,"completed"),*keep=json_object_new_array();
    size_t count=json_object_array_length(done);
    for(size_t i=count>RECEIPTS ? count-RECEIPTS : 0;i<count;i++) {
        J *item=json_object_array_get_idx(done,i);
        if(!expired(now,number(item,"finished"),TTL)) json_object_array_add(keep,json_object_get(item));
    }
    json_object_object_add(state,"completed",keep);
}

J *operation_status(const Operation *op,const char *id,const char *owner,Error *error) {
    if(!hex_id(id)) { fail(error,"bad_request"); return NULL; }
    if(!owner_valid(owner)) { fail(error,"forbidden"); return NULL; }
    J *state=ledger_read(op,error); if(!state) return NULL;
    uint64_t now=clock_now(op); J *receipt=find(state,id,now),*out=NULL;
    if(field_eq(receipt,"owner",owner)) out=view(receipt,now);
    else fail(error,"operation_unknown");
    json_object_put(state); return out;
}
J *operation_submit(const Operation *op,J *request,const char *owner,bool *launch,Error *error) {
    if(launch) *launch=false;
    const char *id=string_value(member(request,"operation_id"));
    if(!launch || !action_supported(request) || !hex_id(id)) { fail(error,"bad_request"); return NULL; }
    if(!owner_valid(owner)) { fail(error,"forbidden"); return NULL; }
    int lock=ledger_lock(op,1,error); if(lock<0) return NULL;
    J *state=ledger_read(op,error),*out=NULL;
    if(!state) goto done;
    uint64_t now=clock_now(op); J *existing=find(state,id,now),*active=member(state,"active");
    if(existing) {
        if(field_eq(existing,"owner",owner)) out=view(existing,now);
        else fail(error,"forbidden");
        goto done;
    }
    if(active && !terminal(active) && !interrupted(active,now)) { fail(error,"busy"); goto done; }
    J *clean=request_capture(request,error); if(!clean) goto done;
    if(active && (!terminal(active) || !expired(now,number(active,"finished"),TTL))) {
        J *archived=view(active,now);
        put_string(archived,"owner",string_value(member(active,"owner")));
        put_int(archived,"finished",(int64_t)(terminal(active) ? number(active,"finished") : now));
        json_object_array_add(member(state,"completed"),archived);
    }
    trim(state,now);
    J *receipt=json_object_new_object();
    put_string(receipt,"id",id); put_string(receipt,"owner",owner);
    put_string(receipt,"phase","queued"); put_int(receipt,"created",(int64_t)now);
    json_object_object_add(receipt,"request",clean); json_object_object_add(state,"active",receipt);
    if(ledger_write(op,state,error)) { out=view(receipt,now); *launch=true; }
done:
    json_object_put(state); lease_release(lock); return out;
}
bool operation_work(const Operation *op,const char *id,Error *error) {
    if(!hex_id(id) || !op || !op->execute) return fail(error,"bad_request");
    int lock=ledger_lock(op,100,error); if(lock<0) return false;
    J *state=ledger_read(op,error),*active=member(state,"active"),*request=NULL;
    uint64_t created=number(active,"created"),pid=(uint64_t)getpid(),start=0;
    bool ok=state!=NULL;
    if(field_eq(active,"id",id) && field_eq(active,"phase","queued") && !interrupted(active,clock_now(op))) {
        start=identity(pid);
        if(!start) ok=fail(error,"operation_interrupted");
        else {
            request=request_capture(member(active,"request"),error);
            if(!request) ok=fail(error,"operation_state_invalid");
            else {
                put_string(active,"phase","running"); put_int(active,"pid",(int64_t)pid); put_int(active,"starttime",(int64_t)start);
                json_object_object_del(active,"request"); ok=ledger_write(op,state,error);
            }
        }
    }
    json_object_put(state); lease_release(lock);
    if(!ok || !request) { json_object_put(request); return ok; }

    J *result=NULL; Error action_error={0};
    for(unsigned i=0;i<50;i++) {
        action_error=(Error){0}; result=op->execute(request,&action_error,op->context);
        if(result || !str_eq(action_error.code,"busy")) break;
        if(i+1<50) delay_ms(100);
    }
    json_object_put(request);
    if(result && !result_valid(result)) { json_object_put(result); result=NULL; action_error.code="internal_error"; }
    lock=ledger_lock(op,100,error);
    if(lock<0) { json_object_put(result); return false; }
    state=ledger_read(op,error); active=member(state,"active");
    ok=state!=NULL;
    if(ok && (!field_eq(active,"id",id) || !field_eq(active,"phase","running") || number(active,"created")!=created ||
              number(active,"pid")!=pid || number(active,"starttime")!=start)) ok=fail(error,"operation_interrupted");
    if(ok) {
        put_string(active,"phase",result ? "succeeded" : "failed");
        put_int(active,"finished",(int64_t)clock_now(op));
        json_object_object_del(active,"pid"); json_object_object_del(active,"starttime");
        if(result) json_object_object_add(active,"result",json_object_get(result));
        else put_string(active,"error",code_valid(action_error.code) ? action_error.code : "internal_error");
        trim(state,clock_now(op)); ok=ledger_write(op,state,error);
    }
    json_object_put(state); lease_release(lock); json_object_put(result); return ok;
}
