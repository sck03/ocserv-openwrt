/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "journal.h"
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static char *path(Journal *journal,const char *name,const char *suffix) {
    Text value={0}; text_format(&value,"%s/%s%s%s",journal->root,name,suffix ? "." : "",suffix ? suffix : "");
    return text_take(&value);
}
static bool save(Journal *journal,Error *error) {
    char *name=path(journal,"state.json",NULL);
    bool ok=file_json_write(name,journal->state,FILE_LIMIT,error); free(name); return ok;
}
bool journal_pending(Journal *journal,bool *pending,Error *error) {
    char *name=path(journal,"state.json",NULL); File source={0};
    bool ok=file_read(name,FILE_LIMIT,&source,error); *pending=source.exists;
    file_free(&source); free(name); return ok;
}
void journal_close(Journal *journal) { json_object_put(journal->state); journal->state=NULL; }
bool journal_begin(Journal *journal,bool was_running,Error *error) {
    bool pending;
    if(!journal_pending(journal,&pending,error)) return false;
    if(pending) return fail(error,"recovery_pending");
    if(!private_directory(journal->root,error)) return false;
    journal_close(journal); journal->state=json_object_new_object();
    put_int(journal->state,"version",2); put_bool(journal->state,"was_running",was_running);
    put_bool(journal->state,"service",false); put_bool(journal->state,"firewall",false);
    json_object_object_add(journal->state,"files",json_object_new_array()); return save(journal,error);
}
bool journal_mark(Journal *journal,const char *key,const char *value,Error *error) {
    if(!journal->state) return fail(error,"rollback_failed");
    if(!strcmp(key,"proxy")) {
        if(!value || (strcmp(value,"openclash") && strcmp(value,"nikki") && strcmp(value,"momo"))) return fail(error,"rollback_failed");
        put_string(journal->state,key,value);
    } else {
        if(strcmp(key,"service") && strcmp(key,"firewall") && strcmp(key,"access")) return fail(error,"rollback_failed");
        if(json_object_get_boolean(member(journal->state,key))) return true;
        put_bool(journal->state,key,true);
    }
    return save(journal,error);
}
bool journal_replace(Journal *journal,const char *name,const File *before,const File *after,Error *error) {
    char *target=journal->resolve(name,journal->context); File current={0};
    if(!target || !journal->state) { free(target); return fail(error,"write_failed"); }
    if((before->exists && before->length>FILE_LIMIT) || (after->exists && after->length>FILE_LIMIT)) {
        free(target); return fail(error,"file_too_large");
    }
    bool ok=file_read(target,FILE_LIMIT,&current,error);
    if(ok && !file_equal(&current,before)) ok=fail(error,"stale_revision");
    file_free(&current);
    J *files=member(journal->state,"files");
    if(ok && !array_limit(files,9)) ok=fail(error,"write_failed");
    for(size_t i=0;ok && i<json_object_array_length(files);i++) {
        if(!strcmp(string_member(json_object_array_get_idx(files,i),"name",""),name)) ok=fail(error,"write_failed");
    }
    if(!ok || file_equal(before,after)) { free(target); return ok; }
    char *old=path(journal,name,"before"), *next=path(journal,name,"after");
    if(before->exists) ok=file_keep(old,before->data,before->length,FILE_LIMIT,error);
    if(ok && after->exists) ok=file_write(next,after->data,after->length,FILE_LIMIT,error);
    if(ok) {
        J *item=json_object_new_object(); put_string(item,"name",name);
        put_bool(item,"existed",before->exists); put_bool(item,"deleted",!after->exists);
        json_object_array_add(files,item); ok=save(journal,error);
    }
    if(ok) ok=after->exists ? file_write(target,after->data,after->length,FILE_LIMIT,error) : file_remove(target,false,error);
    free(old); free(next); free(target); return ok;
}
static bool boolean_field(J *object,const char *key) { return json_object_is_type(member(object,key),json_type_boolean); }
bool journal_restore(Journal *journal,bool boot,Error *error) {
    char *statefile=path(journal,"state.json",NULL); File raw={0};
    bool ok=file_read(statefile,FILE_LIMIT,&raw,error); free(statefile);
    if(!ok) return false;
    journal_close(journal);
    if(!raw.exists) return true;
    Error parse={0}; J *state=parse_json(raw.data,raw.length,false,&parse); file_free(&raw);
    const char *proxy=string_value(member(state,"proxy"));
    if(!state || !json_object_is_type(member(state,"version"),json_type_int) || json_object_get_int(member(state,"version"))!=2 ||
       !array_limit(member(state,"files"),10) || !boolean_field(state,"was_running") || !boolean_field(state,"service") ||
       !boolean_field(state,"firewall") || (member(state,"access") && !boolean_field(state,"access")) ||
       (member(state,"proxy") && (!proxy || (strcmp(proxy,"openclash") && strcmp(proxy,"nikki") && strcmp(proxy,"momo"))))) {
        json_object_put(state); return fail(error,"rollback_failed");
    }
    J *files=member(state,"files"), *seen=json_object_new_object();
    struct {char *target; File before; bool needed;} changes[10]={0}; size_t count=json_object_array_length(files);
    for(size_t i=0;ok && i<count;i++) {
        J *item=json_object_array_get_idx(files,i); const char *name=string_value(member(item,"name"));
        char *target=name ? journal->resolve(name,journal->context) : NULL;
        if(!target || member(seen,name) || !boolean_field(item,"existed") || !boolean_field(item,"deleted")) {
            free(target); ok=false; break;
        }
        put_bool(seen,name,true); changes[i].target=target;
        char *old=path(journal,name,"before"), *next=path(journal,name,"after");
        File after={0}, current={0}; bool existed=json_object_get_boolean(member(item,"existed")), deleted=json_object_get_boolean(member(item,"deleted"));
        if(existed) ok=file_read(old,FILE_LIMIT,&changes[i].before,error) && changes[i].before.exists;
        if(ok && !deleted) ok=file_read(next,FILE_LIMIT,&after,error) && after.exists;
        bool volatile_file=boot && (!strcmp(name,"passwd") || !strncmp(name,"user_",5));
        if(ok && !volatile_file) {
            ok=file_read(target,FILE_LIMIT,&current,error) && (file_equal(&current,&changes[i].before) || file_equal(&current,&after));
            changes[i].needed=ok && !file_equal(&current,&changes[i].before);
        }
        free(old); free(next); file_free(&after); file_free(&current);
    }
    /* Validate the entire journal before touching the first live file. */
    for(size_t i=0;ok && i<count;i++) if(changes[i].needed) {
        File *before=&changes[i].before;
        ok=before->exists ? file_write(changes[i].target,before->data,before->length,FILE_LIMIT,error) : file_remove(changes[i].target,false,error);
    }
    for(size_t i=0;i<count;i++) { free(changes[i].target); file_free(&changes[i].before); }
    json_object_put(seen);
    if(!ok) { json_object_put(state); if(error) error->code="rollback_failed"; return false; }
    journal->state=state;
    return true;
}
bool journal_finish(Journal *journal,Error *error) {
    char *statefile=path(journal,"state.json",NULL);
    bool ok=file_remove(statefile,false,error); free(statefile);
    if(!ok) return false;
    /* State removal is the commit point. Leftover copies must never undo it. */
    J *files=member(journal->state,"files");
    for(size_t i=0;i<json_object_array_length(files);i++) {
        const char *name=string_value(member(json_object_array_get_idx(files,i),"name"));
        char *target=name ? journal->resolve(name,journal->context) : NULL;
        if(target) {
            char *before=path(journal,name,"before"), *after=path(journal,name,"after");
            unlink(before); unlink(after); free(before); free(after); free(target);
        }
    }
    journal_close(journal); return true;
}
