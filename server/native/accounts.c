/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "policy.h"
#include <stdlib.h>
#include <string.h>

static bool alnum_ascii(char c) { return (c>='0'&&c<='9')||(c>='a'&&c<='z')||(c>='A'&&c<='Z'); }
static bool identifier(char c) { return alnum_ascii(c)||c=='_'||c=='.'||c=='@'||c=='-'; }
bool username_valid(const char *value) {
    if(!plain_text(value,64)||!alnum_ascii(*value)) return false;
    for(const char *p=value;*p;p++) if(!identifier(*p)) return false;
    return true;
}
bool group_valid(const char *value) {
    if(!plain_text(value,128)) return false;
    if(!strcmp(value,"*")) return true;
    if(!*value||!identifier(*value)) return false;
    for(const char *p=value;*p;p++) if(!identifier(*p)&&*p!=',') return false;
    return true;
}
bool password_valid(const char *value) { return plain_text(value,128)&&strlen(value)>=8; }
bool password_hash_valid(const char *value) {
    if(!plain_text(value,512)||*value++!='$') return false;
    const char *start=value;
    while(alnum_ascii(*value)) value++;
    if(value==start||*value++!='$') return false;
    start=value;const char *separator=strrchr(value,'$');
    if(!separator||separator==start||!separator[1]) return false;
    for(;value<separator;value++) if(*value==':'||*value==' ') return false;
    for(value=separator+1;*value;value++) if(!alnum_ascii(*value)&&*value!='.'&&*value!='/') return false;
    return true;
}
J *user_status(J *user) {
    J *row=json_object_new_object();const char *name=string_member(user,"name","");
    const char *group=string_value(member(user,"group"));
    if(!member(user,"group")||(group&&!*group)) group="*";
    const char *password=string_member(user,"password","");const char *hash=password;
    while(*hash=='!') hash++;
    const char *access=string_member(user,"access",member(user,"access") ? "invalid" : "direct");
    bool valid_name=username_valid(name),valid_group=group_valid(group),valid_password=password_hash_valid(hash);
    bool valid_access=!strcmp(access,"direct")||!strcmp(access,"proxy");
    if(member(user,"id")) json_object_object_add(row,"id",json_clone(member(user,"id")));
    put_string(row,"name",name);put_string(row,"group",group ? group : "");
    put_bool(row,"invalid_name",!valid_name);put_bool(row,"invalid_group",!valid_group);
    put_string(row,"access",valid_access ? access : "invalid");put_bool(row,"invalid_access",!valid_access);
    put_bool(row,"needs_password",!valid_password);
    put_bool(row,"enabled",valid_name&&valid_group&&valid_access&&valid_password&&*password!='!');
    return row;
}
J *public_users(J *users) {
    J *result=json_object_new_array();
    for(size_t i=0;i<json_object_array_length(users);i++) json_object_array_add(result,user_status(json_object_array_get_idx(users,i)));
    return result;
}
char *password_file(J *users,Error *error) {
    Text output={0};J *seen=json_object_new_object();
    for(size_t i=0;i<json_object_array_length(users);i++) {
        J *user=json_object_array_get_idx(users,i);const char *name=string_member(user,"name","");
        if(!username_valid(name)) continue;
        if(member(seen,name)) { fail(error,"duplicate_user");break; }
        put_bool(seen,name,true);J *status=user_status(user);
        bool bad_group=json_object_get_boolean(member(status,"invalid_group"));
        bool invalid=bad_group||json_object_get_boolean(member(status,"invalid_access"))||json_object_get_boolean(member(status,"needs_password"));
        text_format(&output,"%s:%s:%s\n",name,bad_group ? "*" : string_member(status,"group","*"),invalid ? "!" : string_member(user,"password","!"));
        json_object_put(status);
    }
    json_object_put(seen);
    if(error->code) { text_free(&output);return NULL; }
    return text_take(&output);
}
