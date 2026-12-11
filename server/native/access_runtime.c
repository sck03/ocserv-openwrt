/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "access_runtime.h"
#include "bus.h"
#include "proxy_config.h"
#include "route_runtime.h"
#include <dirent.h>
#include <errno.h>
#include <net/if.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static const char *root(AccessRuntime *r) { return r->root ? r->root : "/var/run/ocserv-access"; }
static char *location(AccessRuntime *r,const char *name) { Text path={0}; text_format(&path,"%s/%s",root(r),name); return text_take(&path); }
static int execute(AccessRuntime *r,const char *const args[],unsigned timeout,Text *output) {
    if(r->execute) return r->execute(args,timeout,output,r->context);
    CommandOptions options={.timeout_ms=timeout,.limit=1024*1024}; return command_run(args,&options,output);
}
static int lock(AccessRuntime *r,Error *error) {
    if(!private_directory(root(r),error)) return -1;
    char *path=location(r,"lock"); int fd=lease_acquire(path,50,100,error); free(path); return fd;
}
static bool load(J **settings,J **users,J **dns,void *context,Error *error) {
    (void)context; Config config={0}; J *source=NULL,*routes=NULL,*input=NULL,*validated=NULL;
    bool ok=config_open(&config,error) && config_load(&config,"ocserv",error);
    if(ok) {
        source=config_section(&config,"ocserv","config");
        if(!field_eq(source,".type","ocserv")) ok=fail(error,"unknown_schema");
    }
    if(ok) {
        *users=config_sections(&config,"ocserv","ocservusers"); *dns=config_sections(&config,"ocserv","dns");
        routes=config_sections(&config,"ocserv","routes"); input=settings_read(source,*dns,routes);
        validated=settings_validate(input,error); ok=validated!=NULL;
        if(ok) *settings=json_clone(member(validated,"settings"));
    }
    json_object_put(source); json_object_put(routes); json_object_put(input); json_object_put(validated); config_close(&config); return ok;
}
bool access_topology_read(J *s,J *lan,J *wan,char device[16],char address[16],Error *error) {
    Pool pools[3]; if(!access_validate(s,"all",pools,error)) return false;
    const char *name=string_member(lan,"l3_device",string_member(lan,"device",""));
    J *addresses=member(lan,"ipv4-address");
    if(!flag(lan,"up") || !device_valid(name) || !array_limit(addresses,128)) return fail(error,"access_topology_changed");
    const char *selected=NULL;
    for(size_t i=0;i<json_object_array_length(addresses);i++) {
        J *row=json_object_array_get_idx(addresses,i),*mask=member(row,"mask"); uint64_t prefix=UINT64_MAX;
        if(json_object_is_type(mask,json_type_int)) prefix=json_object_get_uint64(mask);
        else (void)decimal(string_value(mask),32,&prefix);
        if(prefix==pools[2].prefix && pool_contains(&pools[2],string_value(member(row,"address")))) { selected=string_value(member(row,"address")); break; }
    }
    if(!selected || field_eq(s,"direct_gateway",selected) || field_eq(s,"direct_dns",selected)) return fail(error,"access_topology_changed");
    if(field_eq(s,"proxy_mode","gateway") && (field_eq(s,"proxy_gateway",selected) || field_eq(s,"proxy_dns",selected))) return fail(error,"access_invalid_proxy_gateway");
    if(flag(wan,"up")) return fail(error,"guard_side_router_only");
    snprintf(device,16,"%s",name); snprintf(address,16,"%s",selected); return true;
}
bool access_topology(J *s,char device[16],char address[16],Error *error) {
    J *lan=bus_call("network.interface.lan","status",NULL,4000,error); if(!lan) return false;
    Error ignored={0}; J *wan=bus_call("network.interface.wan","status",NULL,3000,&ignored);
    bool ok=access_topology_read(s,lan,wan,device,address,error); json_object_put(lan); json_object_put(wan);
    return ok && access_offload_supported(error);
}
bool access_offload_supported(Error *error) {
    const char *modules[]={"shortcut_fe","shortcut_fe_ipv6","fast_classifier","sfe"};
    for(size_t i=0;i<sizeof(modules)/sizeof(modules[0]);i++) {
        char path[80]; snprintf(path,sizeof(path),"/sys/module/%s",modules[i]); struct stat st;
        if(!lstat(path,&st) || errno!=ENOENT) return fail(error,"guard_extra_offload");
    }
    return true;
}
static bool batch(AccessRuntime *r,const char *text,Error *error) {
    char *path=location(r,"change.nft");
    bool ok=file_write(path,text,strlen(text),2*1024*1024,error);
    if(ok) {
        const char *args[]={"/usr/sbin/nft","-f",path,NULL};
        ok=execute(r,args,5000,NULL)==0 || fail(error,"access_apply_failed");
        Error cleanup={0}; if(!file_remove(path,true,&cleanup) && ok) ok=fail(error,cleanup.code);
    }
    free(path); return ok;
}
static bool revoke(J *rows,void *context,Error *error) {
    AccessRuntime *r=context; Text changes={0};
    for(size_t i=0;i<json_object_array_length(rows);i++) {
        J *row=json_object_array_get_idx(rows,i);
        text_format(&changes,"destroy element inet lansyra_access %s { %s . %s }\n",string_member(row,"mode",""),string_member(row,"index",""),string_member(row,"address",""));
    }
    bool ok=!changes.length || batch(r,changes.data,error); text_free(&changes); return ok;
}
static bool gate(void *context,Error *error) {
    return batch(context,"flush set inet lansyra_access direct\nflush set inet lansyra_access proxy\n",error);
}
static bool event_locked(AccessRuntime *r,J *env,Error *error) {
    const char *id=string_value(member(env,"ID"));
    if(!id || !*id || strlen(id)>20 || strspn(id,"0123456789")!=strlen(id)) return fail(error,"access_state_invalid");
    SessionStore store={0}; if(!sessions_open(&store,root(r),error)) return false;
    if(field_eq(env,"REASON","disconnect")) {
        J *row=sessions_get(&store,id,error); bool ok=!error->code;
        if(ok && row) { J *rows=json_object_new_array(); json_object_array_add(rows,json_object_get(row)); ok=sessions_remove(&store,rows,revoke,r,error); json_object_put(rows); }
        json_object_put(row); return ok;
    }
    if(!field_eq(env,"REASON","connect")) return fail(error,"bad_action");
    J *s=NULL,*users=NULL,*dns=NULL;
    bool ok=(r->load ? r->load : load)(&s,&users,&dns,r->context,error);
    if(!ok || !field_eq(s,"account_policy","1")) goto done;
    J *user=NULL;
    for(size_t i=0;i<json_object_array_length(users);i++) {
        J *row=json_object_array_get_idx(users,i);
        if(field_eq(row,"name",string_value(member(env,"USERNAME")))) {
            if(user) { ok=fail(error,"duplicate_user"); goto done; } user=row;
        }
    }
    J *status=user_status(user); bool enabled=flag(status,"enabled"); json_object_put(status);
    Pool pools[3]; const char *mode=string_member(user,"access","direct"),*address=string_value(member(env,"IP_REMOTE")),*device=string_value(member(env,"DEVICE"));
    if(!user || !enabled || (strcmp(mode,"direct") && strcmp(mode,"proxy"))) { ok=fail(error,"access_denied"); goto done; }
    if(!access_validate(s,"all",pools,error)) { ok=false; goto done; }
    if(!pool_contains(&pools[!strcmp(mode,"proxy")],address) ||
       (member(env,"IPV6_REMOTE") && !field_eq(env,"IPV6_REMOTE","")) || !device_valid(device) || strncmp(device,"vpns",4) || !device[4]) { ok=fail(error,"access_denied"); goto done; }
    unsigned index=r->ifindex ? r->ifindex(device,r->context) : if_nametoindex(device);
    if(!index || index>INT32_MAX) { ok=fail(error,"access_denied"); goto done; }
    J *record=json_object_new_object(); char number[24]; snprintf(number,sizeof(number),"%u",index);
    put_string(record,"id",id); put_string(record,"name",string_member(user,"name","")); put_string(record,"index",number); put_string(record,"address",address); put_string(record,"mode",mode);
    ok=sessions_add(&store,record,error); json_object_put(record);
    if(ok) { Text rule={0}; text_format(&rule,"add element inet lansyra_access %s { %u . %s }\n",mode,index,address); ok=batch(r,rule.data,error); text_free(&rule); }
done:
    json_object_put(s); json_object_put(users); json_object_put(dns); return ok;
}
bool access_handle(AccessRuntime *r,J *env,Error *error) {
    int fd=lock(r,error); if(fd<0) return false;
    bool ok=event_locked(r,env,error); lease_release(fd); return ok;
}
bool access_event(Error *error) {
    const char *keys[]={"ID","REASON","USERNAME","IP_REMOTE","IPV6_REMOTE","DEVICE"}; J *env=json_object_new_object();
    for(size_t i=0;i<6;i++) { const char *value=getenv(keys[i]); if(value) put_string(env,keys[i],value); }
    AccessRuntime r={0}; bool ok=access_handle(&r,env,error); json_object_put(env); return ok;
}
bool access_remove_user(AccessRuntime *r,const char *name,Error *error) {
    if(!username_valid(name)) return fail(error,"invalid_username");
    int fd=lock(r,error); if(fd<0) return false;
    SessionStore store={0}; bool ok=sessions_open(&store,root(r),error); J *rows=ok ? sessions_all(&store,error) : NULL,*selected=json_object_new_array();
    if(!rows) ok=false;
    for(size_t i=0;ok && i<json_object_array_length(rows);i++) { J *row=json_object_array_get_idx(rows,i); if(field_eq(row,"name",name)) json_object_array_add(selected,json_object_get(row)); }
    if(ok) ok=sessions_remove(&store,selected,revoke,r,error);
    json_object_put(rows); json_object_put(selected); lease_release(fd); return ok;
}
bool access_revoke(const char *name,Error *error) { AccessRuntime r={0}; return access_remove_user(&r,name,error); }
static bool table_listed(const char *data) {
    static const char expected[]="table inet lansyra_access";
    for(const char *line=data;line && *line;) {
        const char *end=strchr(line,'\n'); size_t length=end ? (size_t)(end-line) : strlen(line);
        while(length && (line[length-1]=='\r' || line[length-1]==' ' || line[length-1]=='\t')) length--;
        if(length==sizeof(expected)-1 && !memcmp(line,expected,length)) return true;
        line=end ? end+1 : NULL;
    }
    return false;
}
static int table_status(AccessRuntime *r) {
    const char *args[]={"/usr/sbin/nft","list","tables",NULL}; Text output={0};
    int code=execute(r,args,3000,&output);
    if(code) { text_free(&output); return -1; }
    int status=table_listed(output.data) ? 0 : 1; text_free(&output); return status;
}
bool access_stop_runtime(AccessRuntime *r,Error *error) {
    int fd=lock(r,error); if(fd<0) return false;
    int status=table_status(r); bool ok=status==0 ? gate(r,error) : status==1;
    if(!ok) fail(error,"access_apply_failed");
    SessionStore store={0}; if(ok) ok=sessions_open(&store,root(r),error) && sessions_clear(&store,error);
    lease_release(fd); return ok;
}
bool access_stop(Error *error) { AccessRuntime r={0}; return access_stop_runtime(&r,error); }
static bool clear(AccessRuntime *r,Error *error) {
    RouteRuntime routes={0}; if(!routes_clear(&routes,error)) return false;
    int status=table_status(r);
    if(status!=0) return status==1 || fail(error,"access_apply_failed");
    const char *args[]={"/usr/sbin/nft","delete","table","inet","lansyra_access",NULL};
    return execute(r,args,8000,NULL)==0 || fail(error,"access_apply_failed");
}
bool access_cleanup(Error *error) {
    AccessRuntime r={0}; int fd=lock(&r,error); if(fd<0) return false;
    bool ok=clear(&r,error); lease_release(fd); return ok;
}
static bool prepare(AccessRuntime *r,Error *error) {
    J *s=NULL,*users=NULL,*dns=NULL,*plan=NULL,*keep=json_object_new_object(); Config config={0}; char *rules=NULL; DIR *dir=NULL;
    bool ok=load(&s,&users,&dns,NULL,error); if(!ok) goto done;
    const char *rules_path="/var/run/ocserv-access.nft";
    if(!field_eq(s,"account_policy","1")) { ok=clear(r,error) && file_remove(rules_path,true,error); goto done; }
    char device[16],address[16]; if(!(ok=access_topology(s,device,address,error) && config_open(&config,error))) goto done;
    plan=proxy_plan(&config,s,NULL,NULL,error); if(error->code) { ok=false; goto done; }
    if(!proxy_matches(&config,plan)) { ok=fail(error,"access_proxy_acl_conflict"); goto done; }
    if(!(ok=private_directory("/var/etc/ocserv-users",error))) goto done;
    for(size_t i=0;ok && i<json_object_array_length(users);i++) {
        J *user=json_object_array_get_idx(users,i),*status=user_status(user); bool enabled=flag(status,"enabled"); json_object_put(status); if(!enabled) continue;
        const char *name=string_member(user,"name",""); if(member(keep,name)) { ok=fail(error,"invalid_existing_user"); break; }
        put_bool(keep,name,true); char *profile=access_profile(s,user,dns,error); Text path={0}; text_format(&path,"/var/etc/ocserv-users/%s",name);
        ok=profile && file_keep(path.data,profile,strlen(profile),FILE_LIMIT,error); free(profile); text_free(&path);
    }
    if(!ok) goto done;
    dir=opendir("/var/etc/ocserv-users"); if(!dir) { ok=fail(error,"read_failed"); goto done; }
    for(;;) {
        errno=0; struct dirent *entry=readdir(dir); if(!entry) { if(errno) ok=fail(error,"read_failed"); break; }
        if(!username_valid(entry->d_name) || member(keep,entry->d_name)) continue;
        Text path={0}; text_format(&path,"/var/etc/ocserv-users/%s",entry->d_name); ok=file_remove(path.data,true,error); text_free(&path); if(!ok) break;
    }
    if(!ok) goto done;
    rules=access_nft(s,device,error); ok=rules && file_keep(rules_path,rules,strlen(rules),FILE_LIMIT,error); if(!ok) goto done;
    const char *check[]={"/usr/sbin/nft","-c","-f",rules_path,NULL},*apply[]={"/usr/sbin/nft","-f",rules_path,NULL};
    ok=(execute(r,check,8000,NULL)==0 && execute(r,apply,8000,NULL)==0) || fail(error,"access_apply_failed");
    if(ok) {
        RouteRuntime routes={.gate=gate,.context=r}; ok=routes_apply(&routes,s,device,address,error);
        if(!ok) { Error ignored={0}; (void)gate(r,&ignored); }
    }
done:
    if(dir) closedir(dir);
    json_object_put(s); json_object_put(users); json_object_put(dns); json_object_put(plan); json_object_put(keep); config_close(&config); free(rules); return ok;
}
bool access_prepare(Error *error) {
    AccessRuntime r={0}; int fd=lock(&r,error); if(fd<0) return false;
    bool ok=prepare(&r,error); lease_release(fd); return ok;
}
