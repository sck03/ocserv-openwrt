/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _GNU_SOURCE
#include "account_action.h"
#include "access_runtime.h"
#include "occtl.h"
#include <crypt.h>
#include <pthread.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static void wipe(void *data,size_t length) {
    volatile unsigned char *cursor=data;
    while(length--) *cursor++=0;
}
#ifndef LANSYRA_HAVE_CRYPT_R
static pthread_mutex_t crypt_mutex=PTHREAD_MUTEX_INITIALIZER;
#endif
static char *hash_password(const char *password,Error *error) {
    static const char alphabet[]="./0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";
    unsigned char random[16]; char salt_chars[17],salt[22];
    if(!random_bytes(random,sizeof(random),error)) return NULL;
    for(size_t i=0;i<sizeof(random);i++) salt_chars[i]=alphabet[random[i]%64];
    salt_chars[sizeof(random)]=0;
    snprintf(salt,sizeof(salt),"$6$%s$",salt_chars);
    char *result=NULL;
#ifdef LANSYRA_HAVE_CRYPT_R
    struct crypt_data state={0}; char *encoded=crypt_r(password,salt,&state);
    if(encoded && password_hash_valid(encoded)) result=copy_string(encoded);
    wipe(&state,sizeof(state));
#else
    if(!pthread_mutex_lock(&crypt_mutex)) {
        char *encoded=crypt(password,salt);
        if(encoded && password_hash_valid(encoded)) result=copy_string(encoded);
        pthread_mutex_unlock(&crypt_mutex);
    }
#endif
    wipe(random,sizeof(random)); wipe(salt_chars,sizeof(salt_chars)); wipe(salt,sizeof(salt));
    if(!result) fail(error,"hash_failed");
    return result;
}
static bool is_running(const AccountRuntime *runtime) {
    return runtime && runtime->running ? runtime->running(runtime->context) : service_running();
}
static bool can_terminate(const AccountRuntime *runtime) {
    return runtime && runtime->terminate_supported ? runtime->terminate_supported(runtime->context) : occtl_supports_terminate();
}
static int terminate_user(const AccountRuntime *runtime,const char *name) {
    return runtime && runtime->terminate_user ? runtime->terminate_user(name,runtime->context) : occtl_terminate_user(name);
}
static bool user_absent(const AccountRuntime *runtime,const char *name) {
    return runtime && runtime->sessions_absent ? runtime->sessions_absent(name,runtime->context) : occtl_absent(name);
}
static bool revoke_access(const AccountRuntime *runtime,const char *name,Error *error) {
    return runtime && runtime->access_revoke ? runtime->access_revoke(name,error,runtime->context) : access_revoke(name,error);
}
static const char *runtime_path(const AccountRuntime *runtime) {
    return runtime && runtime->runtime_config ? runtime->runtime_config : "/var/etc/ocserv.conf";
}
static const char *password_path(const AccountRuntime *runtime) {
    return runtime && runtime->password_path ? runtime->password_path : "/var/etc/ocpasswd";
}
static const char *profile_root(const AccountRuntime *runtime) {
    return runtime && runtime->profile_root ? runtime->profile_root : USER_ROOT;
}
static const char *backup_root(const AccountRuntime *runtime) {
    return runtime && runtime->backup_root ? runtime->backup_root : "/etc/ocserv/easy-backup";
}
static const char *var_etc_path(const AccountRuntime *runtime) {
    return runtime && runtime->var_etc_path ? runtime->var_etc_path : "/var/etc";
}
static bool write_users(Snapshot *snapshot,J *users,Error *error) {
    J *remaining=json_object_new_object(); bool ok=true;
    for(size_t i=0;i<json_object_array_length(snapshot->users);i++) {
        J *user=json_object_array_get_idx(snapshot->users,i); const char *id=string_member(user,"id","");
        if(*id) json_object_object_add(remaining,id,json_object_get(user));
    }
    for(size_t i=0;ok && i<json_object_array_length(users);i++) {
        J *user=json_object_array_get_idx(users,i); const char *id=string_member(user,"id","");
        J *before=*id ? member(remaining,id) : NULL; char *section=NULL;
        if(*id && !before) { ok=fail(error,"write_failed"); break; }
        if(!before && !config_add(&snapshot->uci,"ocserv","ocservusers",&section,error)) { ok=false; break; }
        if(!before || !json_object_equal(before,user)) {
            const char *name=string_value(member(user,"name")),*password=string_value(member(user,"password"));
            const char *group=string_member(user,"group","*"),*access=string_member(user,"access","direct");
            if(!name || !password) ok=fail(error,"write_failed");
            else {
                const char *target=before ? id : section;
                ok=config_string(&snapshot->uci,"ocserv",target,"name",name,error) &&
                    config_string(&snapshot->uci,"ocserv",target,"group",group,error) &&
                    config_string(&snapshot->uci,"ocserv",target,"password",password,error) &&
                    config_string(&snapshot->uci,"ocserv",target,"access",access,error);
            }
        }
        if(before) json_object_object_del(remaining,id);
        free(section);
    }
    json_object_object_foreach(remaining,deleted,row) {
        (void)row;
        if(ok) ok=config_delete(&snapshot->uci,"ocserv",deleted,NULL,error);
    }
    json_object_put(remaining); return ok;
}
static bool profile_replace(Snapshot *snapshot,const char *root,const char *username,const char *content,bool exists,Error *error) {
    if(!username_valid(username)) return fail(error,"invalid_username");
    Text path={0},logical={0}; text_format(&path,"%s/%s",root,username); text_format(&logical,"user_%s",username);
    File before={0}; bool ok=file_read(path.data,FILE_LIMIT,&before,error);
    File after={.data=(char *)content,.length=exists ? strlen(content) : 0,.exists=exists};
    if(ok && !file_equal(&before,&after)) ok=transaction_commit_from(snapshot,logical.data,&before,&after,error);
    file_free(&before); text_free(&path); text_free(&logical); return ok;
}
static bool ensure_directory(const char *path,mode_t mode,Error *error) {
    struct stat st;
    if(!lstat(path,&st)) return S_ISDIR(st.st_mode) || fail(error,"write_failed");
    if(errno!=ENOENT || (mkdir(path,mode) && errno!=EEXIST)) return fail(error,"write_failed");
    return !lstat(path,&st) && S_ISDIR(st.st_mode) ? true : fail(error,"write_failed");
}
static J *effect(const char *name) { J *value=json_object_new_object(); put_string(value,"effect",name); return value; }

J *account_action_at(Snapshot *snapshot,J *request,const AccountRuntime *runtime,Error *error) {
    if(!snapshot || !request || !json_object_is_type(request,json_type_object)) { fail(error,"bad_request"); return NULL; }
    J *auth=member(snapshot->config,"auth");
    if(auth && (!string_value(auth) || strcmp(string_value(auth),"plain"))) { fail(error,"plain_auth_required"); return NULL; }
    bool running=is_running(runtime);
    if(running) {
        File config={0}; Error read_error={0};
        bool readable=file_read(runtime_path(runtime),FILE_LIMIT,&config,&read_error);
        bool standard=readable && config.exists && standard_auth(config.data);
        file_free(&config);
        if(!standard) { fail(error,"custom_auth_file"); return NULL; }
    }
    J *changed=users_change(snapshot->users,request,hash_password,error);
    if(!changed) return NULL;
    J *users=member(changed,"users"),*revoke_value=member(changed,"revoke");
    const char *revoke=string_value(revoke_value);
    if(json_object_equal(users,snapshot->users)) { J *response=effect("unchanged"); json_object_put(changed); return response; }
    if(running && revoke && !can_terminate(runtime)) { json_object_put(changed); fail(error,"upgrade_required"); return NULL; }

    File old_passwd={0}; char *passwd=password_file(users,error);
    if(!passwd || !file_read(password_path(runtime),FILE_LIMIT,&old_passwd,error)) {
        free(passwd); file_free(&old_passwd); json_object_put(changed); return NULL;
    }
    if(!transaction_begin_checked_at(snapshot,running,false,backup_root(runtime),password_path(runtime),error)) {
        free(passwd); file_free(&old_passwd); json_object_put(changed); return NULL;
    }
    bool ok=write_users(snapshot,users,error) && transaction_commit_config(snapshot,"ocserv",&snapshot->source,error);
    J *retained=json_object_new_object();
    for(size_t i=0;ok && i<json_object_array_length(users);i++) {
        J *user=json_object_array_get_idx(users,i),*status=user_status(user);
        if(flag(status,"enabled")) put_bool(retained,string_member(user,"name",""),true);
        json_object_put(status);
    }
    const char *root=profile_root(runtime);
    if(ok && field_eq(snapshot->config,"account_policy","1")) {
        ok=private_directory(root,error);
        J *settings=ok ? settings_read(snapshot->config,snapshot->dns,snapshot->routes) : NULL;
        if(ok && !settings) ok=fail(error,"unknown_schema");
        for(size_t i=0;ok && i<json_object_array_length(users);i++) {
            J *user=json_object_array_get_idx(users,i); const char *name=string_member(user,"name","");
            if(member(retained,name) && field_eq(request,"name",name)) {
                char *profile=access_profile(settings,user,snapshot->dns,error);
                ok=profile && profile_replace(snapshot,root,name,profile,true,error); free(profile);
            }
        }
        json_object_put(settings);
        if(ok && revoke) {
            ok=transaction_mark_service_at(snapshot,runtime ? runtime->invalidate_online : NULL,runtime ? runtime->context : NULL,error);
            if(ok) ok=revoke_access(runtime,revoke,error);
        }
    }
    for(size_t i=0;ok && i<json_object_array_length(snapshot->users);i++) {
        J *user=json_object_array_get_idx(snapshot->users,i); const char *name=string_member(user,"name","");
        if(username_valid(name) && !member(retained,name)) ok=profile_replace(snapshot,root,name,NULL,false,error);
    }
    if(ok) ok=ensure_directory(var_etc_path(runtime),0755,error);
    File next_passwd={.data=passwd,.length=strlen(passwd),.exists=true};
    if(ok) ok=transaction_commit_from(snapshot,"passwd",&old_passwd,&next_passwd,error);
    const char *result=running ? "updated_live" : "saved";
    if(ok && running && revoke) {
        ok=transaction_mark_service_at(snapshot,runtime ? runtime->invalidate_online : NULL,runtime ? runtime->context : NULL,error);
        if(ok && terminate_user(runtime,revoke)!=0 && !user_absent(runtime,revoke)) ok=fail(error,"terminate_failed");
        if(ok) result="terminated";
    }
    json_object_put(retained); free(passwd); file_free(&old_passwd); json_object_put(changed);
    if(!ok) { transaction_abort_with_hooks(snapshot,runtime ? runtime->recovery_hooks : NULL,error); return NULL; }
    if(!transaction_finish_with_hooks(snapshot,runtime ? runtime->recovery_hooks : NULL,error)) return NULL;
    return effect(result);
}
J *account_action(Snapshot *snapshot,J *request,Error *error) {
    return account_action_at(snapshot,request,NULL,error);
}
