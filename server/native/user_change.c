/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "policy.h"
#include <stdlib.h>
#include <string.h>

J *users_change(J *users,J *request,PasswordHasher hasher,char **passwords,Error *error) {
    if(passwords) *passwords=NULL;
    if(!array_limit(users,4096) || !json_object_is_type(request,json_type_object)) { fail(error,"bad_request"); return NULL; }
    bool remove=field_eq(request,"action","delete_user");
    if(!remove && !field_eq(request,"action","save_user")) { fail(error,"bad_action"); return NULL; }
    J *copy=json_clone(users), *target=NULL; size_t index=0; char *revoke=NULL, *encoded=NULL;
    const char *id=string_member(request,"id","");
    for(size_t i=0;i<json_object_array_length(copy);i++) {
        J *user=json_object_array_get_idx(copy,i);
        if(*id && field_eq(user,"id",id)) { target=user; index=i; }
    }
    if((*id || remove) && !target) { fail(error,"user_not_found"); goto failed; }
    if(remove) {
        const char *name=string_value(member(target,"name")); if(username_valid(name)) revoke=copy_string(name);
        json_object_array_del_idx(copy,index,1);
    } else {
        const char *name=string_value(member(request,"name"));
        const char *group=string_member(request,"group","*");
        const char *mode=string_member(request,"access",string_member(target,"access","direct"));
        J *password_value=member(request,"password");
        const char *password=password_value ? string_value(password_value) : "";
        if(!username_valid(name)) { fail(error,"invalid_username"); goto failed; }
        if(!group_valid(group) || (member(request,"group") && !string_value(member(request,"group")))) { fail(error,"invalid_group"); goto failed; }
        if(!json_object_is_type(member(request,"enabled"),json_type_boolean)) { fail(error,"bad_request"); goto failed; }
        if((member(request,"access") && !string_value(member(request,"access"))) || (strcmp(mode,"direct") && strcmp(mode,"proxy"))) { fail(error,"invalid_access_mode"); goto failed; }
        for(size_t i=0;i<json_object_array_length(copy);i++) {
            J *user=json_object_array_get_idx(copy,i);
            if(user!=target && field_eq(user,"name",name)) { fail(error,"duplicate_user"); goto failed; }
        }
        if(!password) { fail(error,"invalid_password"); goto failed; }
        if(!target && !*password) { fail(error,"password_required"); goto failed; }
        if(*password && !password_valid(password)) { fail(error,"invalid_password"); goto failed; }
        const char *previous=string_member(target,"password",""), *raw=previous;
        while(*raw=='!') raw++;
        if(!*password && !password_hash_valid(raw)) { fail(error,"password_required"); goto failed; }
        encoded=*password ? hasher(password,error) : copy_string(raw);
        if(!encoded || !password_hash_valid(encoded)) { fail(error,"hash_failed"); goto failed; }
        if(!flag(request,"enabled")) { Text disabled={0}; text_format(&disabled,"!%s",encoded); free(encoded); encoded=text_take(&disabled); }
        if(target && (!field_eq(target,"name",name) || !str_eq(string_member(target,"access","direct"),mode) ||
            !str_eq(string_member(target,"group","*"),group) || (!field_eq(target,"password",encoded) && !(*previous=='!' && flag(request,"enabled") && !*password)))) {
            const char *old=string_value(member(target,"name")); if(username_valid(old)) revoke=copy_string(old);
        }
        if(!target) { target=json_object_new_object(); json_object_array_add(copy,target); }
        put_string(target,"name",name); put_string(target,"group",group); put_string(target,"password",encoded); put_string(target,"access",mode);
    }
    char *passwd=password_file(copy,error); if(!passwd) goto failed;
    if(passwords) *passwords=passwd; else free(passwd);
    J *result=json_object_new_object(); json_object_object_add(result,"users",copy);
    if(revoke) put_string(result,"revoke",revoke); else put_bool(result,"revoke",false);
    free(revoke); free(encoded); return result;
failed:
    json_object_put(copy); free(revoke); free(encoded); return NULL;
}
