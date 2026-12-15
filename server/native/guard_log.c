/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "guard_log.h"
#include "backend.h"
#include "guard_state.h"
#include <time.h>

#define LOG_PATH WORK_ROOT "/native-guard-log.json"
#define LOG_LIMIT ((size_t)65536)
enum { MAX_ROWS=256, TTL_SECONDS=86400 };

static bool allowed(const char *value,const char *const items[],size_t count) {
    for(size_t i=0;i<count;i++) if(str_eq(value,items[i])) return true;
    return false;
}
static bool known_step(const char *value) {
    const char *const steps[]={"request","confirmation","apply","restore","operation_failed","restore_failed","proxy_connect"};
    return allowed(value,steps,sizeof(steps)/sizeof(steps[0]));
}
static const char *public_code(const char *value) {
    const char *const codes[]={"enable","disable","enabled","start","boot","pending","completed","running"};
    return allowed(value,codes,sizeof(codes)/sizeof(codes[0])) ? value : guard_public_failure(value);
}
static J *entry(const char *step,const char *code,int64_t time) {
    J *row=json_object_new_object(); put_string(row,"step",step); put_string(row,"code",code); put_int(row,"time",time); return row;
}
J *guard_log_project(J *rows,int64_t now) {
    J *out=json_object_new_array();
    if(now<=0 || !array_limit(rows,MAX_ROWS)) return out;
    for(size_t i=0;i<json_object_array_length(rows);i++) {
        J *row=json_object_array_get_idx(rows,i),*stamp=member(row,"time");
        int64_t time=json_object_get_int64(stamp);
        const char *step=string_value(member(row,"step")),*code=public_code(string_value(member(row,"code")));
        if(known_step(step) && code && json_object_is_type(stamp,json_type_int) && time>0 && time<=now && now-time<TTL_SECONDS)
            json_object_array_add(out,entry(step,code,time));
    }
    return out;
}
J *guard_log_read(void) {
    Error ignored={0}; J *rows=file_json_read(LOG_PATH,LOG_LIMIT,&ignored),*out=json_object_new_object();
    json_object_object_add(out,"entries",guard_log_project(rows,(int64_t)time(NULL)));
    put_int(out,"retention_hours",TTL_SECONDS/3600); put_int(out,"max_entries",MAX_ROWS);
    json_object_put(rows); return out;
}
static void update(const char *step,const char *code) {
    int64_t now=(int64_t)time(NULL); if(now<=0) return;
    Error ignored={0}; int lock=lease_acquire(WORK_ROOT "/native-guard-log.lock",1,0,&ignored);
    if(lock<0) return;
    J *rows=file_json_read(LOG_PATH,LOG_LIMIT,&ignored),*out=guard_log_project(rows,now);
    if(step && code) {
        if(json_object_array_length(out)==MAX_ROWS) json_object_array_del_idx(out,0,1);
        json_object_array_add(out,entry(step,code,now));
    }
    if(json_object_array_length(out)) {
        if(!json_object_equal(out,rows)) (void)file_json_write(LOG_PATH,out,LOG_LIMIT,&ignored);
    } else (void)file_remove(LOG_PATH,true,&ignored);
    json_object_put(out); json_object_put(rows); lease_release(lock);
}
void guard_log_prune(void) { update(NULL,NULL); }
void guard_log_event(const char *step,const char *code) {
    if(known_step(step) && code) update(step,public_code(code));
}
