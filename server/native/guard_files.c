/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "guard_files.h"
#include "guard_ownership.h"
#include <stdlib.h>
#include <string.h>

void guard_stage_free(GuardStage *stage) {
    for(size_t i=0;i<stage->count;i++) {
        GuardFileChange *entry=&stage->files[i];
        free(entry->path); file_free(&entry->before); file_free(&entry->after);
    }
    *stage=(GuardStage){0};
}
static GuardFileChange *add(GuardStage *stage,const char *prefix,const char *name,Error *error) {
    if(stage->count==sizeof(stage->files)/sizeof(stage->files[0])) { fail(error,"guard_state_invalid"); return NULL; }
    GuardFileChange *entry=&stage->files[stage->count++]; Text path={0}; text_format(&path,"%s%s",prefix ? prefix : "",name);
    entry->path=text_take(&path);
    if(!file_read(entry->path,FILE_LIMIT,&entry->before,error)) return NULL;
    return entry;
}
static bool matches_record(const File *current,J *record) {
    const char *text=string_value(record);
    if(!text) return !current->exists;
    size_t length=(size_t)json_object_get_string_len(record);
    return current->exists && current->length==length && (!length || !memcmp(text,current->data,length));
}
static size_t package_operations(J *state,const char *name) {
    J *ops=member(state,"ops"); size_t count=0;
    for(size_t i=0;i<json_object_array_length(ops);i++) if(field_eq(json_object_array_get_idx(ops,i),"package",name)) count++;
    return count;
}
static bool stage_config(GuardStage *stage,J *state,const char *prefix,const char *package,bool restore,Error *error) {
    size_t touched=package_operations(state,package);
    if(restore && !touched) return true;
    Text name={0}; text_format(&name,"/etc/config/%s",package);
    GuardFileChange *entry=add(stage,prefix,name.data,error); text_free(&name);
    if(!entry) return false;
    if(!restore && !matches_record(&entry->before,member(member(state,"before"),package))) return fail(error,"stale_revision");
    if(!touched) return true;
    if(!entry->before.exists) {
        if(!restore) return fail(error,"guard_state_invalid");
        stage->preserved+=touched; return true;
    }
    Config uci={0}; size_t changed=0,preserved=0;
    bool ok=config_open(&uci,error) && config_import(&uci,package,&entry->before,error) &&
        guard_merge_config(&uci,state,package,restore,&changed,&preserved,error);
    if(ok && changed) {
        ok=config_export(&uci,package,&entry->after,error);
        entry->changed=ok && !file_equal(&entry->before,&entry->after);
    }
    stage->preserved+=preserved; config_close(&uci); return ok;
}
static bool stage_file(GuardStage *stage,J *row,const char *prefix,bool restore,Error *error) {
    GuardFileChange *entry=add(stage,prefix,string_value(member(row,"path")),error); if(!entry) return false;
    File next={0}; GuardChange change=guard_file_change(&entry->before,row,restore,&next);
    if(change==GUARD_CONFLICT) return fail(error,"stale_revision");
    if(change==GUARD_PRESERVE) stage->preserved++;
    if(change==GUARD_REPLACE) {
        if(next.length>FILE_LIMIT) return fail(error,"file_too_large");
        entry->after=next;
        if(next.exists) entry->after.data=copy_string(next.data);
        entry->changed=true;
    }
    return true;
}
bool guard_stage_build(GuardStage *stage,J *state,const char *prefix,bool restore,Error *error) {
    if(stage->count || stage->valid || !guard_state_validate(state,error)) return fail(error,"guard_state_invalid");
    bool ok=true; J *files=member(state,"files");
    for(size_t i=0;ok && i<GUARD_PACKAGE_COUNT;i++) ok=stage_config(stage,state,prefix,guard_packages[i],restore,error);
    for(size_t i=0;ok && i<json_object_array_length(files);i++) ok=stage_file(stage,json_object_array_get_idx(files,i),prefix,restore,error);
    if(!ok) { guard_stage_free(stage); return false; }
    stage->valid=true; return true;
}
static bool unmodified(GuardFileChange *entry,Error *error) {
    File current={0}; bool ok=file_read(entry->path,FILE_LIMIT,&current,error) && (file_equal(&entry->before,&current) || fail(error,"stale_revision"));
    file_free(&current); return ok;
}
bool guard_stage_commit(GuardStage *stage,Error *error) {
    if(!stage->valid) return fail(error,"guard_state_invalid");
    stage->valid=false; /* Never replay a plan after even a partial write. */
    for(size_t i=0;i<stage->count;i++) if(!unmodified(&stage->files[i],error)) return false;
    for(size_t i=0;i<stage->count;i++) {
        GuardFileChange *entry=&stage->files[i];
        if(!entry->changed) continue;
        if(!unmodified(entry,error)) return false;
        bool ok=entry->after.exists ? file_write(entry->path,entry->after.data,entry->after.length,FILE_LIMIT,error) : file_remove(entry->path,false,error);
        if(!ok) return false;
    }
    return true;
}
