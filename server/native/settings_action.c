/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "backend.h"
#include "network_config.h"
#include "proxy_config.h"
#include "runtime.h"
#include "service.h"
#include "settings_action.h"
#include "transaction.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *const managed_options[]={
    "tcp-port","udp-port","max-clients","max-same-clients","dpd","ipv4-network","ipv4-netmask",
    "ipv6-network","dns","route","auth","compression","predictable-ips","cisco-client-compat",
    "default-domain","server-cert","server-key","split-dns","tunnel-all-dns","ping-leases",
    "listen-mptcp","rx-data-per-sec","tx-data-per-sec"
};

static bool space(char c) { return c==' '||c=='\t'||c=='\r'||c=='\v'||c=='\f'; }
static bool word(char c) { return (c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='-'; }
static bool managed_override(const File *extra) {
    const char *text=extra->data ? extra->data : ""; size_t length=extra->length,position=0;
    while(position<length) {
        size_t end=position; while(end<length&&text[end]!='\n') end++;
        size_t start=position; while(start<end&&space(text[start])) start++;
        size_t key=start; while(start<end&&word(text[start])) start++;
        size_t key_end=start; while(start<end&&space(text[start])) start++;
        if(key_end>key&&start<end&&text[start]=='=') {
            for(size_t i=0;i<sizeof(managed_options)/sizeof(*managed_options);i++) {
                size_t n=strlen(managed_options[i]);
                if(n==key_end-key&&!memcmp(text+key,managed_options[i],n)) return true;
            }
        }
        position=end+(end<length);
    }
    return false;
}
static bool read_file(const char *path,size_t limit,File *file,void *context,Error *error) {
    (void)context; return file_read(path,limit,file,error);
}
static bool read_proxy(const char *name,File *file,Error *error) {
    Text path={0}; text_format(&path,"/etc/config/%s",name);
    bool ok=file_read(path.data,FILE_LIMIT,file,error); text_free(&path); return ok;
}
static bool proxy_unchanged(const char *name,const File *before,Error *error) {
    File current={0}; bool ok=read_proxy(name,&current,error);
    if(ok&&!file_equal(before,&current)) ok=fail(error,"stale_revision");
    file_free(&current); return ok;
}
static void signature_part(uint32_t hash[3],const char *value) {
    revision_update(hash,value,strlen(value));
}
static void signature_field(uint32_t hash[3],const char *value) {
    size_t length=strlen(value); char prefix[sizeof(size_t)*3+2];
    int count=snprintf(prefix,sizeof(prefix),"%zu:",length);
    if(count>0) revision_update(hash,prefix,(size_t)count);
    revision_update(hash,value,length);
}
J *settings_proposed(J *previous,J *values,J *dns,J *routes) {
    J *proposed=clone(values),*dns_values=json_object_new_array(),*route_values=json_object_new_array();
    for(size_t i=0;i<json_object_array_length(dns);i++)
        json_object_array_add(dns_values,json_object_new_string(string_member(json_object_array_get_idx(dns,i),"ip","")));
    for(size_t i=0;i<json_object_array_length(routes);i++) {
        J *row=json_object_array_get_idx(routes,i); Text route={0};
        text_format(&route,"%s/%s",string_member(row,"ip",""),string_member(row,"netmask",""));
        json_object_array_add(route_values,json_object_new_string(route.data)); text_free(&route);
    }
    json_object_object_add(proposed,"dns",dns_values); json_object_object_add(proposed,"routes",route_values);
    put_string(proposed,"route_mode",json_object_array_length(routes) ? "split" : "all");
    put_string(proposed,"easy_public_url",string_member(previous,"easy_public_url",""));
    return proposed;
}
static int compare_key(const void *left,const void *right) {
    const char *const *a=left,*const *b=right; return strcmp(*a,*b);
}
void settings_impact_token(Snapshot *snapshot,bool running,bool changed,bool firewall_aligned,J *values,J *dns,J *routes,
    const File proxies[3],J *proxy_plan_value,char output[25]) {
    uint32_t hash[3]={1,7,0};
    signature_part(hash,snapshot->revision);
    signature_part(hash,running ? "true" : "false");
    signature_part(hash,changed ? "true" : "false");
    signature_part(hash,firewall_aligned ? "true" : "false");
    size_t count=(size_t)json_object_object_length(values);
    const char *local_keys[64]; const char **keys=count<=64 ? local_keys : allocate(count,sizeof(*keys)); size_t used=0;
    json_object_object_foreach(values,key,value) { (void)value; keys[used++]=key; }
    qsort(keys,used,sizeof(*keys),compare_key);
    for(size_t i=0;i<used;i++) { signature_field(hash,keys[i]); signature_field(hash,string_member(values,keys[i],"")); }
    if(keys!=local_keys) free(keys);
    signature_field(hash,"dns"); char number[32]; snprintf(number,sizeof(number),"%zu",json_object_array_length(dns)); signature_field(hash,number);
    for(size_t i=0;i<json_object_array_length(dns);i++) signature_field(hash,string_member(json_object_array_get_idx(dns,i),"ip",""));
    signature_field(hash,"routes"); snprintf(number,sizeof(number),"%zu",json_object_array_length(routes)); signature_field(hash,number);
    for(size_t i=0;i<json_object_array_length(routes);i++) {
        J *row=json_object_array_get_idx(routes,i); signature_field(hash,string_member(row,"ip","")); signature_field(hash,string_member(row,"netmask",""));
    }
    for(size_t i=0;i<3;i++) if(proxies[i].exists) revision_update(hash,proxies[i].data,proxies[i].length);
    J *file=member(proxy_plan_value,"file"); const char *before=string_value(member(file,"before"));
    if(before) signature_part(hash,before);
    revision_text(hash,output);
}
static bool effect_is(J *request,const char *name) { return field_eq(request,"action",name); }
static J *effect(const char *name) { J *out=json_object_new_object(); put_string(out,"effect",name); return out; }
static bool begin_transaction(Snapshot *snapshot,bool running,bool firewall,Error *error) {
    bool ok=transaction_begin(snapshot,running,firewall,error);
    if(!ok&&snapshot->journal.state) {
        const char *cause=error->code; Error rollback={0};
        if(!transaction_recover_journal(&snapshot->journal,false,NULL,&rollback)) error->code="rollback_failed";
        else error->code=cause;
    }
    return ok;
}
static bool rollback_transaction(Snapshot *snapshot,Error *error) {
    const char *cause=error->code ? error->code : "write_failed"; Error rollback={0};
    if(!transaction_recover_journal(&snapshot->journal,false,NULL,&rollback)) error->code="rollback_failed";
    else error->code=cause;
    return false;
}
static bool finish_transaction(Snapshot *snapshot,Error *error) {
    if(journal_finish(&snapshot->journal,error)) return true;
    return rollback_transaction(snapshot,error);
}
static bool commit_config(Snapshot *snapshot,const char *package,const File *before,Error *error) {
    File after={0}; bool ok=config_export(&snapshot->uci,package,&after,error);
    if(ok) ok=transaction_commit_from(snapshot,package,before,&after,error);
    file_free(&after); return ok;
}
static bool mark_service(Snapshot *snapshot,Error *error) {
    bool first=!flag(snapshot->journal.state,"service");
    if(!journal_mark(&snapshot->journal,"service",NULL,error)) return false;
    if(first) online_invalidate();
    return true;
}
static bool service_command_as(const char *service,unsigned timeout,const char *action,const char *code,Error *error) {
    Error step={0};
    return service_command(service,timeout,action,&step) || fail(error,code);
}
static bool reload_firewall(Snapshot *snapshot,Error *error) {
    if(!journal_mark(&snapshot->journal,"firewall",NULL,error)) return false;
    const char *check[]={"/sbin/fw4","check",NULL}; CommandOptions options={.timeout_ms=10000,.limit=COMMAND_LIMIT}; Text output={0};
    int status=command_run(check,&options,&output); text_free(&output);
    if(status!=0) return fail(error,"firewall_check_failed");
    return service_command_as("firewall",20,"reload","firewall_reload_failed",error);
}
static bool wait_proxy(const char *name,bool managed,Error *error) {
    for(unsigned i=0;i<30;i++) { if(proxy_ready(name,managed)) return true; if(i<29) delay_ms(1000); }
    return fail(error,"guard_proxy_failed");
}
static bool commit_dns_routes(Snapshot *snapshot,J *dns,J *routes,Error *error) {
    for(size_t i=0;i<json_object_array_length(snapshot->dns);i++) {
        if(!config_delete(&snapshot->uci,"ocserv",string_member(json_object_array_get_idx(snapshot->dns,i),"id",""),NULL,error)) return false;
    }
    for(size_t i=0;i<json_object_array_length(snapshot->routes);i++) {
        if(!config_delete(&snapshot->uci,"ocserv",string_member(json_object_array_get_idx(snapshot->routes,i),"id",""),NULL,error)) return false;
    }
    for(size_t i=0;i<json_object_array_length(dns);i++) {
        char *id=NULL; J *row=json_object_array_get_idx(dns,i); J *ip=member(row,"ip");
        bool ok=config_add(&snapshot->uci,"ocserv","dns",&id,error)&&config_set(&snapshot->uci,"ocserv",id,"ip",ip,error);
        free(id); if(!ok) return false;
    }
    for(size_t i=0;i<json_object_array_length(routes);i++) {
        char *id=NULL; J *row=json_object_array_get_idx(routes,i); bool ok=config_add(&snapshot->uci,"ocserv","routes",&id,error);
        if(ok) ok=config_set(&snapshot->uci,"ocserv",id,"ip",member(row,"ip"),error)&&config_set(&snapshot->uci,"ocserv",id,"netmask",member(row,"netmask"),error);
        free(id); if(!ok) return false;
    }
    return true;
}
static bool write_settings(Config *config,J *values,Error *error) {
    json_object_object_foreach(values,key,value) if(!config_set(config,"ocserv","config",key,value,error)) return false;
    return true;
}
static bool restart_service(Snapshot *snapshot,Error *error) {
    if(!mark_service(snapshot,error)) return false;
    if(!service_command_as("ocserv",15,"restart","restart_failed",error)) return false;
    if(!service_wait(true,"restart_failed",error)) return false;
    return true;
}
static bool apply_transaction(Snapshot *snapshot,J *values,J *dns,J *routes,J *impact,J *proxy_plan_value,
    const File proxies[3],const char *proxy_name,bool proxy_changed,bool proxy_enabled,bool running,Error *error) {
    bool account_changed=flag(impact,"account_rules"),reload=flag(impact,"firewall_reload");
    if(account_changed&&running) {
        if(!mark_service(snapshot,error)) return false;
        if(!service_command("ocserv",15,"stop",error)) return fail(error,"service_failed");
        if(!service_wait(false,"service_failed",error)) return false;
    }
    if(!write_settings(&snapshot->uci,values,error)||!commit_dns_routes(snapshot,dns,routes,error)) return false;
    if(reload) {
        if(!snapshot->firewall.exists) return fail(error,"firewall_unavailable");
        if(!firewall_apply(&snapshot->uci,values,error)) return false;
    }
    if(!commit_config(snapshot,"ocserv",&snapshot->source,error)) return false;
    if(proxy_changed&&proxy_name) {
        if(!journal_mark(&snapshot->journal,"proxy",proxy_name,error)||!proxy_apply(&snapshot->uci,proxy_plan_value,error)) return false;
        size_t index=!strcmp(proxy_name,proxy_names[0]) ? 0 : !strcmp(proxy_name,proxy_names[1]) ? 1 : 2;
        if(!commit_config(snapshot,proxy_name,&proxies[index],error)) return false;
        J *file=member(proxy_plan_value,"file"); const char *before=string_value(member(file,"before")),*after=string_value(member(file,"after"));
        if(before&&after) {
            const char *suffix=!strcmp(proxy_name,"nikki") ? "nikki_template" : "momo_template";
            Text name={0}; text_add(&name,suffix); File prior={.data=(char *)before,.length=strlen(before),.exists=true};
            File next={.data=(char *)after,.length=strlen(after),.exists=true};
            bool ok=transaction_commit_from(snapshot,name.data,&prior,&next,error); text_free(&name); if(!ok) return false;
        }
    }
    if(account_changed) {
        if(!journal_mark(&snapshot->journal,"access",NULL,error)||!access_prepare(error)) return false;
    }
    if(reload) {
        if(!commit_config(snapshot,"firewall",&snapshot->firewall,error)||!reload_firewall(snapshot,error)) return false;
    }
    if(proxy_changed&&proxy_name) {
        if(!service_command_as(proxy_name,90,"restart","guard_proxy_failed",error)) return false;
        if(proxy_enabled&&!wait_proxy(proxy_name,field_eq(values,"account_policy","1"),error)) return false;
    }
    if(running&&!restart_service(snapshot,error)) return false;
    return true;
}

J *settings_action(Snapshot *snapshot,J *request,Error *error) {
    if(!snapshot||!request||(!effect_is(request,"settings")&&!effect_is(request,"settings_plan"))) { fail(error,"bad_request"); return NULL; }
    J *validated=NULL,*previous=NULL,*proposed=NULL,*impact=NULL,*flow=NULL,*proxy_plan_value=NULL,*response=NULL;
    J *values=NULL,*dns=NULL,*routes=NULL,*capacity=NULL,*bandwidth=NULL; File proxies[3]={0}; bool running=false,firewall_aligned=false,changed=false;
    const char *proxy_name=NULL; bool proxy_enabled=false,proxy_changed=false; char token[25]={0};
    validated=settings_validate(member(request,"settings"),error); if(!validated) goto done;
    values=member(validated,"settings"); dns=member(validated,"dns"); routes=member(validated,"routes");
    if(managed_override(&snapshot->extra)) { fail(error,"custom_override"); goto done; }
    previous=settings_read(snapshot->config,snapshot->dns,snapshot->routes);
    proposed=settings_proposed(previous,values,dns,routes);
    if(!config_pending("ocserv",error)||!config_pending("firewall",error)) goto done;
    for(size_t i=0;i<3;i++) {
        if(!config_pending(proxy_names[i],error)||!read_proxy(proxy_names[i],&proxies[i],error)) goto done;
        if(proxies[i].exists&&!config_import(&snapshot->uci,proxy_names[i],&proxies[i],error)) goto done;
    }
    proxy_plan_value=proxy_plan(&snapshot->uci,values,read_file,NULL,error);
    if(error->code) goto done;
    proxy_name=string_member(proxy_plan_value,"name",NULL);
    for(size_t i=0;i<3;i++) if(!proxy_unchanged(proxy_names[i],&proxies[i],error)) goto done;
    proxy_changed=!proxy_matches(&snapshot->uci,proxy_plan_value);
    if(proxy_name) {
        size_t index=!strcmp(proxy_name,proxy_names[0]) ? 0 : !strcmp(proxy_name,proxy_names[1]) ? 1 : 2;
        if(!proxies[index].exists) { fail(error,"access_requires_proxy"); goto done; }
        const char *option=index ? "enabled" : "enable";
        proxy_enabled=str_eq(config_get(&snapshot->uci,proxy_name,"config",option,""),"1");
    }
    if(field_eq(values,"account_policy","1")) {
        if(!field_eq(values,"proxy_mode","gateway")) {
            const char *selected=proxy_select(&snapshot->uci,values,error);
            if(error->code||!str_eq(selected,proxy_name)) { if(!error->code) fail(error,"access_requires_proxy"); goto done; }
        }
        char device[16],address[16]; if(!access_topology(proposed,device,address,error)) goto done;
    }
    if(snapshot->firewall.exists) {
        firewall_aligned=firewall_matches(&snapshot->uci,proposed,error);
        if(error->code) goto done;
    }
    flow=offloading_plan(&snapshot->uci,field_eq(values,"account_policy","1"),error); if(!flow) goto done;
    running=service_running(); impact=settings_impact(previous,proposed,running,proxy_changed,firewall_aligned,flow,&changed,error);
    if(!impact) goto done;
    if(proxy_changed&&proxy_name) put_string(impact,"proxy_restart",proxy_name);
    settings_impact_token(snapshot,running,changed,firewall_aligned,values,dns,routes,proxies,proxy_plan_value,token);
    if(effect_is(request,"settings_plan")) {
        capacity=capacity_describe(values,error); bandwidth=bandwidth_plan(values,error);
        if(!capacity||!bandwidth) goto done;
        response=effect("settings_plan"); json_object_object_add(response,"impact",clone(impact));
        put_string(response,"impact_token",token); json_object_object_add(response,"capacity",capacity); capacity=NULL;
        json_object_object_add(response,"bandwidth",bandwidth); bandwidth=NULL; goto done;
    }
    J *impact_token_value=member(request,"impact_token");
    if(impact_token_value&&(!json_object_is_type(impact_token_value,json_type_boolean)||json_object_get_boolean(impact_token_value))) {
        const char *provided=string_value(impact_token_value);
        if(!provided||strcmp(provided,token)) { fail(error,"stale_revision"); goto done; }
    }
    if(json_object_equal(previous,proposed)&&firewall_aligned&&!proxy_changed) {
        if(str_eq(string_member(values,"easy_public_url",""),string_member(previous,"easy_public_url",""))) { response=effect("unchanged"); goto done; }
        if(!begin_transaction(snapshot,running,false,error)) goto done;
        if(!config_set(&snapshot->uci,"ocserv","config","easy_public_url",member(values,"easy_public_url"),error)||
           !commit_config(snapshot,"ocserv",&snapshot->source,error)) { rollback_transaction(snapshot,error); goto done; }
        if(!finish_transaction(snapshot,error)) goto done;
        response=effect("address_saved"); goto done;
    }
    if(json_object_equal(previous,proposed)&&!proxy_changed) {
        if(!snapshot->firewall.exists) { fail(error,"firewall_unavailable"); goto done; }
        if(!begin_transaction(snapshot,running,true,error)) goto done;
        bool ok=true;
        if(!str_eq(string_member(values,"easy_public_url",""),string_member(previous,"easy_public_url","")))
            ok=config_set(&snapshot->uci,"ocserv","config","easy_public_url",member(values,"easy_public_url"),error)&&commit_config(snapshot,"ocserv",&snapshot->source,error);
        if(ok) ok=firewall_apply(&snapshot->uci,previous,error)&&commit_config(snapshot,"firewall",&snapshot->firewall,error)&&reload_firewall(snapshot,error);
        if(!ok) { rollback_transaction(snapshot,error); goto done; }
        if(!finish_transaction(snapshot,error)) goto done;
        response=effect("firewall_repaired"); goto done;
    }
    if(!config_load(&snapshot->uci,"dhcp",error)) goto done;
    J *dnsmasq=config_sections(&snapshot->uci,"dhcp","dnsmasq");
    const char *domain=string_member(json_object_array_get_idx(dnsmasq,0),"domain",""); J *candidate_config=clone(snapshot->config);
    json_object_object_foreach(values,key,value) json_object_object_add(candidate_config,key,clone(value));
    char *candidate=config_render(snapshot->template.data ? snapshot->template.data : "",snapshot->extra.data ? snapshot->extra.data : "",
        candidate_config,dns,routes,domain,error);
    json_object_put(candidate_config); json_object_put(dnsmasq);
    if(!candidate) goto done;
    if(!standard_auth(candidate)) { free(candidate); fail(error,"custom_auth_file"); goto done; }
    if(running&&!json_object_is_type(member(request,"allow_restart"),json_type_boolean)) { fail(error,"restart_confirmation_required"); goto done; }
    if(running&&!json_object_get_boolean(member(request,"allow_restart"))) { fail(error,"restart_confirmation_required"); goto done; }
    char *passwd=password_file(snapshot->users,error);
    if(!passwd) { free(candidate); goto done; }
    bool ready=service_certificates(error);
    if(!ready) error->code="certificate_init_failed";
    if(ready) ready=runtime_check(candidate,passwd,error);
    free(candidate); free(passwd); if(!ready) goto done;
    if(!snapshot->firewall.exists) { fail(error,"firewall_unavailable"); goto done; }
    if(!begin_transaction(snapshot,running,flag(impact,"firewall_reload"),error)) goto done;
    if(!apply_transaction(snapshot,values,dns,routes,impact,proxy_plan_value,proxies,proxy_name,proxy_changed,proxy_enabled,running,error)) {
        rollback_transaction(snapshot,error); goto done;
    }
    if(!finish_transaction(snapshot,error)) goto done;
    response=effect(running ? "restarted" : "saved"); json_object_object_add(response,"impact",clone(impact));
done:
    if(error->code) { json_object_put(response); response=NULL; }
    json_object_put(validated); json_object_put(previous); json_object_put(proposed); json_object_put(impact); json_object_put(flow);
    json_object_put(proxy_plan_value); json_object_put(capacity); json_object_put(bandwidth);
    for(size_t i=0;i<3;i++) file_free(&proxies[i]);
    return response;
}
