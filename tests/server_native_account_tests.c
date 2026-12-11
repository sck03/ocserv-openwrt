/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _GNU_SOURCE
#include "account_action.h"
#include "account_cli.h"
#include "config.h"
#include <crypt.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static unsigned checks;
#define CHECK(x) do { checks++; if(!(x)) { fprintf(stderr,"check failed %s:%d: %s\n",__FILE__,__LINE__,#x); exit(1); } } while(0)
typedef struct {
    char root[512],live[512],journal[512],backup[512],profiles[512],var_etc[512];
    char source[512],passwd[512],runtime_config[512];
    bool running,supported,absent;
    int terminate_status;
    unsigned capability_calls,terminate_calls,absent_calls,invalidate_calls,access_revoke_calls,recovery_commands,recovery_waits;
    TransactionHooks recovery;
} Fixture;
static J *json(const char *text) {
    Error error={0}; J *value=parse_json(text,strlen(text),false,&error);
    CHECK(value && !error.code); return value;
}
static void set_path(char *out,size_t length,const char *root,const char *part) {
    int n=snprintf(out,length,"%s/%s",root,part); CHECK(n>0 && (size_t)n<length);
}
static char *resolve_file(const char *name,void *context) {
    Fixture *f=context;
    if(!strcmp(name,"ocserv")) return copy_string(f->source);
    if(!strcmp(name,"passwd")) return copy_string(f->passwd);
    if(!strncmp(name,"user_",5) && username_valid(name+5)) {
        Text path={0}; text_format(&path,"%s/%s",f->profiles,name+5); return text_take(&path);
    }
    return NULL;
}
static bool running(void *context) { return ((Fixture *)context)->running; }
static bool terminate_supported(void *context) {
    Fixture *f=context; f->capability_calls++; return f->supported;
}
static int terminate(const char *name,void *context) {
    Fixture *f=context; CHECK(username_valid(name)); f->terminate_calls++; return f->terminate_status;
}
static bool sessions_absent(const char *name,void *context) {
    Fixture *f=context; CHECK(username_valid(name)); f->absent_calls++; return f->absent;
}
static void invalidate(void *context) { ((Fixture *)context)->invalidate_calls++; }
static bool revoke_access(const char *name,Error *error,void *context) {
    Fixture *f=context; (void)error; CHECK(username_valid(name)); f->access_revoke_calls++; return true;
}
static bool recovery_command(const char *service,unsigned timeout,const char *action,Error *error,void *context) {
    Fixture *f=context; (void)error; CHECK(!strcmp(service,"ocserv") && timeout==15 && !strcmp(action,"restart"));
    f->recovery_commands++; return true;
}
static bool recovery_wait(bool expected,const char *code,Error *error,void *context) {
    Fixture *f=context; (void)code; (void)error; CHECK(expected); f->recovery_waits++; return true;
}
static void paths(Fixture *f,const char *root) {
    snprintf(f->root,sizeof(f->root),"%s",root); set_path(f->live,sizeof(f->live),root,"live");
    set_path(f->journal,sizeof(f->journal),root,"journal"); set_path(f->backup,sizeof(f->backup),root,"backup");
    set_path(f->profiles,sizeof(f->profiles),root,"profiles"); set_path(f->var_etc,sizeof(f->var_etc),root,"var-etc");
    set_path(f->source,sizeof(f->source),f->live,"ocserv"); set_path(f->passwd,sizeof(f->passwd),f->var_etc,"ocpasswd");
    set_path(f->runtime_config,sizeof(f->runtime_config),f->var_etc,"runtime.conf");
}
static void setup(Fixture *f) {
    char template[]="/tmp/lansyra-account-XXXXXX"; char *root=mkdtemp(template); CHECK(root);
    paths(f,root); CHECK(!mkdir(f->live,0700) && !mkdir(f->journal,0700) && !mkdir(f->backup,0700));
    CHECK(!mkdir(f->profiles,0700) && !mkdir(f->var_etc,0700));
    char hash[128]="$6$fixturesalt$"; size_t used=strlen(hash);
    memset(hash+used,'a',86); hash[used+86]=0;
    Text source={0}; text_format(&source,
        "config ocserv config\n option auth plain\n option account_policy 0\n"
        "config ocservusers alice\n option name alice\n option group '*'\n option password '%s'\n option access direct\n"
        "config ocservusers broken\n option name 'bad:name'\n option group 'bad:group'\n option password invalid\n option legacy keep-me\n",hash);
    Error error={0}; CHECK(file_write(f->source,source.data,source.length,FILE_LIMIT,&error)); text_free(&source);
    CHECK(file_write(f->passwd,"alice:*:fixture\n",16,FILE_LIMIT,&error));
    const char *auth="auth = \"plain[passwd=/var/etc/ocpasswd]\"\n";
    CHECK(file_write(f->runtime_config,auth,strlen(auth),FILE_LIMIT,&error));
    f->recovery=(TransactionHooks){.service_command=recovery_command,.service_wait=recovery_wait,
        .invalidate_online=invalidate,.context=f};
}
static void open_snapshot(Snapshot *snapshot,Fixture *f) {
    memset(snapshot,0,sizeof(*snapshot)); Error error={0};
    snapshot->journal=(Journal){.root=f->journal,.resolve=resolve_file,.context=f};
    CHECK(config_open(&snapshot->uci,&error));
    CHECK(file_read(f->source,FILE_LIMIT,&snapshot->source,&error) && snapshot->source.exists);
    CHECK(config_import(&snapshot->uci,"ocserv",&snapshot->source,&error));
    snapshot->config=config_section(&snapshot->uci,"ocserv","config");
    snapshot->users=config_sections(&snapshot->uci,"ocserv","ocservusers");
    snapshot->dns=json("[]"); snapshot->routes=json("[]");
    for(size_t i=0;i<json_object_array_length(snapshot->users);i++) {
        J *user=json_object_array_get_idx(snapshot->users,i); put_string(user,"id",string_member(user,".name",""));
        json_object_object_del(user,".name"); json_object_object_del(user,".type");
        if(!member(user,"access")) put_string(user,"access","direct");
    }
}
static AccountRuntime runtime(Fixture *f) {
    return (AccountRuntime){.running=running,.terminate_supported=terminate_supported,.terminate_user=terminate,
        .sessions_absent=sessions_absent,.access_revoke=revoke_access,.invalidate_online=invalidate,.recovery_hooks=&f->recovery,
        .runtime_config=f->runtime_config,.password_path=f->passwd,.profile_root=f->profiles,
        .backup_root=f->backup,.var_etc_path=f->var_etc,.context=f};
}
static J *save_request(const char *id,const char *name,const char *password,const char *group) {
    Text text={0}; text_format(&text,"{\"action\":\"save_user\",\"id\":\"%s\",\"name\":\"%s\",\"password\":\"%s\",\"group\":\"%s\",\"access\":\"direct\",\"enabled\":true}",id ? id : "",name,password,group);
    J *request=json(text.data); text_free(&text); return request;
}
static J *delete_request(const char *id) {
    Text text={0}; text_format(&text,"{\"action\":\"delete_user\",\"id\":\"%s\"}",id);
    J *request=json(text.data); text_free(&text); return request;
}
static char *section_id(Config *config,const char *name) {
    J *rows=config_sections(config,"ocserv","ocservusers"); char *result=NULL;
    for(size_t i=0;i<json_object_array_length(rows);i++) {
        J *row=json_object_array_get_idx(rows,i);
        if(field_eq(row,"name",name)) { result=copy_string(string_member(row,".name","")); break; }
    }
    json_object_put(rows); return result;
}
static void check_effect(J *response,const char *expected) {
    CHECK(response && field_eq(response,"effect",expected)); json_object_put(response);
}
static void check_passwd(Fixture *f,const char *username,bool expected) {
    File file={0}; Error error={0}; CHECK(file_read(f->passwd,FILE_LIMIT,&file,&error) && file.exists);
    bool found=false; size_t name_length=strlen(username);
    for(size_t offset=0;offset<file.length;) {
        size_t end=offset; while(end<file.length && file.data[end]!=10) end++;
        if(end-offset>name_length && !memcmp(file.data+offset,username,name_length) && file.data[offset+name_length]==':') found=true;
        offset=end<file.length ? end+1 : end;
    }
    CHECK(found==expected); CHECK(strstr(file.data,"StrongPassword42")==NULL);
    file_free(&file);
}
static void local_actions(Fixture *f) {
    Snapshot snapshot={0}; open_snapshot(&snapshot,f); AccountRuntime rt=runtime(f); Error error={0};
    J *request=save_request(NULL,"bob","StrongPassword42","*");
    check_effect(account_action_at(&snapshot,request,&rt,&error),"saved"); CHECK(!error.code); json_object_put(request);
    char *bob_section=section_id(&snapshot.uci,"bob"); CHECK(bob_section);
    const char *hash=config_get(&snapshot.uci,"ocserv",bob_section,"password","");
    CHECK(password_hash_valid(hash) && strcmp(hash,"StrongPassword42"));
    char *verified=crypt("StrongPassword42",hash);
    CHECK(verified && !strcmp(verified,hash)); free(bob_section);
    CHECK(!strcmp(config_get(&snapshot.uci,"ocserv","broken","password",""),"invalid"));
    CHECK(!strcmp(config_get(&snapshot.uci,"ocserv","broken","legacy",""),"keep-me"));
    check_passwd(f,"bob",true);
    char *bob=section_id(&snapshot.uci,"bob"); CHECK(bob && *bob); snapshot_close(&snapshot);

    open_snapshot(&snapshot,f); request=delete_request(bob);
    check_effect(account_action_at(&snapshot,request,&rt,&error),"saved"); CHECK(!error.code); json_object_put(request); free(bob);
    char *missing=section_id(&snapshot.uci,"bob"); CHECK(!missing); free(missing);
    CHECK(!strcmp(config_get(&snapshot.uci,"ocserv","broken","password",""),"invalid"));
    check_passwd(f,"bob",false); snapshot_close(&snapshot);
}
static void account_policy_actions(Fixture *f) {
    Snapshot snapshot={0}; open_snapshot(&snapshot,f); AccountRuntime rt=runtime(f); Error error={0};
    const char *settings[][2]={{"account_policy","1"},{"home_network","192.168.19.0/24"},
        {"direct_gateway","192.168.19.1"},{"direct_dns","192.168.19.1"}};
    for(size_t i=0;i<sizeof(settings)/sizeof(settings[0]);i++) {
        put_string(snapshot.config,settings[i][0],settings[i][1]);
        CHECK(config_string(&snapshot.uci,"ocserv","config",settings[i][0],settings[i][1],&error));
    }
    Text alice_profile={0}; text_format(&alice_profile,"%s/alice",f->profiles);
    CHECK(file_write(alice_profile.data,"stale profile",13,FILE_LIMIT,&error));
    J *request=save_request("alice","alice","","staff");
    check_effect(account_action_at(&snapshot,request,&rt,&error),"saved"); CHECK(!error.code);
    json_object_put(request); CHECK(f->access_revoke_calls==1);
    File profile={0}; CHECK(file_read(alice_profile.data,FILE_LIMIT,&profile,&error) && profile.exists);
    CHECK(strstr(profile.data,"Generated account policy") && !strstr(profile.data,"stale profile")); file_free(&profile);
    snapshot_close(&snapshot);

    open_snapshot(&snapshot,f); request=delete_request("alice");
    check_effect(account_action_at(&snapshot,request,&rt,&error),"saved"); CHECK(!error.code && f->access_revoke_calls==2);
    json_object_put(request); snapshot_close(&snapshot);
    CHECK(file_read(alice_profile.data,FILE_LIMIT,&profile,&error) && !profile.exists); file_free(&profile); text_free(&alice_profile);
    f->invalidate_calls=0; f->access_revoke_calls=0;
}
static void live_actions(Fixture *f) {
    f->running=true; AccountRuntime rt=runtime(f); Snapshot snapshot={0}; open_snapshot(&snapshot,f); Error error={0};
    char *alice=section_id(&snapshot.uci,"alice");
    if(!alice) {
        J *create=save_request(NULL,"alice","StrongPassword42","*");
        check_effect(account_action_at(&snapshot,create,&rt,&error),"updated_live"); CHECK(!error.code); json_object_put(create); snapshot_close(&snapshot);
        open_snapshot(&snapshot,f); alice=section_id(&snapshot.uci,"alice");
    }
    CHECK(alice && *alice);
    J *request=save_request(alice,"alice","","staff"); f->supported=false;
    J *response=account_action_at(&snapshot,request,&rt,&error);
    CHECK(!response && str_eq(error.code,"upgrade_required") && f->capability_calls==1 && f->terminate_calls==0);
    json_object_put(request); error.code=NULL;
    request=save_request(alice,"alice","","staff"); f->supported=true; f->terminate_status=0;
    check_effect(account_action_at(&snapshot,request,&rt,&error),"terminated"); CHECK(!error.code && f->terminate_calls==1 && f->invalidate_calls==1);
    json_object_put(request); CHECK(!strcmp(config_get(&snapshot.uci,"ocserv",alice,"group",""),"staff")); free(alice); snapshot_close(&snapshot);

    open_snapshot(&snapshot,f); request=save_request(NULL,"charlie","StrongPassword42","*");
    check_effect(account_action_at(&snapshot,request,&rt,&error),"updated_live"); CHECK(!error.code && f->terminate_calls==1);
    json_object_put(request); snapshot_close(&snapshot);

    open_snapshot(&snapshot,f); alice=section_id(&snapshot.uci,"alice"); CHECK(alice);
    request=save_request(alice,"alice","","staff2"); free(alice);
    f->terminate_status=1; f->absent=false; unsigned commands=f->recovery_commands;
    response=account_action_at(&snapshot,request,&rt,&error);
    CHECK(!response && str_eq(error.code,"terminate_failed") && f->absent_calls==1);
    CHECK(f->recovery_commands==commands+1 && f->recovery_waits==1);
    json_object_put(request); error.code=NULL; check_passwd(f,"alice",true); snapshot_close(&snapshot);
    open_snapshot(&snapshot,f); alice=section_id(&snapshot.uci,"alice"); CHECK(alice);
    CHECK(!strcmp(config_get(&snapshot.uci,"ocserv",alice,"group",""),"staff")); free(alice); snapshot_close(&snapshot);
}
static void preflight_failures(Fixture *f) {
    f->running=false; Snapshot snapshot={0}; open_snapshot(&snapshot,f); AccountRuntime rt=runtime(f); Error error={0};
    put_string(snapshot.config,"auth","pam"); J *request=save_request(NULL,"dave","StrongPassword42","*");
    J *response=account_action_at(&snapshot,request,&rt,&error);
    CHECK(!response && str_eq(error.code,"plain_auth_required") && !snapshot.journal.state);
    json_object_put(request); snapshot_close(&snapshot);
}
static void stale_snapshot(Fixture *f) {
    Snapshot snapshot={0}; open_snapshot(&snapshot,f); AccountRuntime rt=runtime(f); Error error={0};
    CHECK(file_write(f->source,"external change\n",16,FILE_LIMIT,&error));
    J *request=save_request(NULL,"eve","StrongPassword42","*");
    J *response=account_action_at(&snapshot,request,&rt,&error);
    CHECK(!response && str_eq(error.code,"stale_revision"));
    File file={0}; CHECK(file_read(f->source,FILE_LIMIT,&file,&error) && !strcmp(file.data,"external change\n")); file_free(&file);
    json_object_put(request); snapshot_close(&snapshot);
}
static void clean_directory(const char *path) {
    DIR *dir=opendir(path); CHECK(dir); struct dirent *entry;
    while((entry=readdir(dir))) {
        if(!strcmp(entry->d_name,".") || !strcmp(entry->d_name,"..")) continue;
        Text child={0}; text_format(&child,"%s/%s",path,entry->d_name); CHECK(!unlink(child.data)); text_free(&child);
    }
    CHECK(!closedir(dir) && !rmdir(path));
}
static void account_cli_projection(void) {
    Error error={0}; Snapshot snapshot={.revision="fixture-revision"};
    const char source[]="[{\"id\":\"cfg001\",\"name\":\"staff01\",\"group\":\"team1\",\"access\":\"proxy\",\"password\":\"!disabled\"}]";
    snapshot.users=parse_json(source,sizeof(source)-1,false,&error); CHECK(snapshot.users);
    J *request=account_cli_request(&snapshot,"staff01","","test-pass-01",&error);
    CHECK(request && field_eq(request,"id","cfg001") && !flag(request,"enabled") && field_eq(request,"revision","fixture-revision"));
    CHECK(field_eq(request,"access","proxy") && field_eq(request,"group","team1")); json_object_put(request);
    request=account_cli_request(&snapshot,"staff02","direct","test-pass-02",&error);
    CHECK(request && field_eq(request,"id","") && flag(request,"enabled") && field_eq(request,"group","*")); json_object_put(request);
    json_object_array_add(snapshot.users,json_clone(json_object_array_get_idx(snapshot.users,0)));
    CHECK(!account_cli_request(&snapshot,"staff01",NULL,"test-pass-01",&error) && str_eq(error.code,"duplicate_user"));
    json_object_put(snapshot.users);
    char input[]="test-pass-01\ntest-pass-02\n"; FILE *stream=fmemopen(input,sizeof(input)-1,"r"); CHECK(stream);
    error=(Error){0}; CHECK(!account_cli("save","staff01",NULL,stream,&error) && str_eq(error.code,"password_mismatch"));
    CHECK(!fclose(stream));
}
int main(void) {
    account_cli_projection();
    Fixture fixture={0}; setup(&fixture); local_actions(&fixture); account_policy_actions(&fixture); live_actions(&fixture); preflight_failures(&fixture); stale_snapshot(&fixture);
    clean_directory(fixture.live); clean_directory(fixture.journal); clean_directory(fixture.backup);
    clean_directory(fixture.profiles); clean_directory(fixture.var_etc); CHECK(!rmdir(fixture.root));
    printf("native account actions: %u checks passed\n",checks); return 0;
}
