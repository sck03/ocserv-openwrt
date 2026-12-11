/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "account_cli.h"
#include <string.h>

static bool valid(const char *name,const char *mode,Error *error) {
    if(!username_valid(name)) return fail(error,"invalid_username");
    return (!mode || !*mode || str_eq(mode,"direct") || str_eq(mode,"proxy")) || fail(error,"invalid_access_mode");
}
J *account_cli_request(const Snapshot *snapshot,const char *name,const char *mode,const char *password,Error *error) {
    if(!valid(name,mode,error)) return NULL;
    if(!password_valid(password)) { fail(error,"invalid_password"); return NULL; }
    J *target=NULL;
    for(size_t i=0;i<json_object_array_length(snapshot->users);i++) {
        J *row=json_object_array_get_idx(snapshot->users,i);
        if(field_eq(row,"name",name)) {
            if(target) { fail(error,"duplicate_user"); return NULL; }
            target=row;
        }
    }
    J *request=json_object_new_object();
    put_string(request,"action","save_user"); put_string(request,"revision",snapshot->revision);
    put_string(request,"id",string_member(target,"id","")); put_string(request,"name",name);
    put_string(request,"group",string_member(target,"group","*"));
    put_string(request,"access",mode && *mode ? mode : string_member(target,"access","direct"));
    put_bool(request,"enabled",*string_member(target,"password","")!='!');
    put_string(request,"password",password); return request;
}
static void clear(volatile char *buffer,size_t size) { while(size--) *buffer++=0; }
bool account_cli(const char *command,const char *name,const char *mode,FILE *input,Error *error) {
    if(!valid(name,mode,error)) return false;
    if(str_eq(command,"validate")) return true;
    if(!str_eq(command,"save")) return fail(error,"bad_action");
    char data[260]; size_t bytes=fread(data,1,sizeof(data),input);
    char *first=memchr(data,'\n',bytes),*last=first ? memchr(first+1,'\n',bytes-(size_t)(first+1-data)) : NULL;
    bool match=feof(input) && !ferror(input) && last && last==data+bytes-1 &&
        !memchr(data,0,bytes) && first-data==last-first-1 && !memcmp(data,first+1,(size_t)(first-data));
    if(!match) { clear(data,sizeof(data)); return fail(error,"password_mismatch"); }
    *first=0;
    Snapshot snapshot={0}; J *request=NULL;
    if(snapshot_open(&snapshot,error)) request=account_cli_request(&snapshot,name,mode,data,error);
    clear(data,sizeof(data)); snapshot_close(&snapshot);
    if(!request) return false;
    J *result=backend_action(request,NULL,error); json_object_put(request);
    const char *effect=string_value(member(result,"effect"));
    bool ok=effect!=NULL;
    if(ok) printf("Account: %s\n",effect);
    json_object_put(result); return ok || fail(error,"action_failed");
}
