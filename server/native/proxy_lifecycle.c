/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "proxy_lifecycle.h"
#include "maintenance_network.h"
#include "guard_log.h"
#include "guard_state.h"
#include "proxy_runtime.h"
#include "service.h"
#include "transaction.h"
#include <ctype.h>
#include <stdlib.h>
#include <string.h>

static const char *const vpn_section="lansyra_vpn";
static J *single(const char *value) {
    J *list=json_object_new_array(); json_object_array_add(list,json_object_new_string(value)); return list;
}
static bool option(Config *uci,const char *pkg,const char *section,const char *key,J *value,bool *changed,Error *error) {
    J *row=config_section(uci,pkg,section);
    bool equal=json_object_equal(member(row,key),value); json_object_put(row);
    if(equal) return true;
    if(!config_set(uci,pkg,section,key,value,error)) return false;
    *changed=true; return true;
}
bool proxy_ingress_config(Config *uci,const ProxyProvider *provider,const Pool *pool,const char *ipv6,bool *changed,Error *error) {
    *changed=false;
    if(!provider || !provider->ingress || proxy_provider(provider->name)!=provider || !pool || !ipv6) return fail(error,"guard_proxy_unsupported");
    const char *name=provider->name;
    if(!config_get(uci,name,"proxy",NULL,NULL)) return fail(error,"guard_proxy_mode");
    const char *type=config_get(uci,name,vpn_section,NULL,NULL);
    if(type && !str_eq(type,"lan_access_control")) return fail(error,"guard_section_conflict");
    J *acls=config_sections(uci,name,"lan_access_control");
    bool first=field_eq(json_object_array_get_idx(acls,0),".name",vpn_section); json_object_put(acls);
    bool ok=type || config_string(uci,name,vpn_section,NULL,"lan_access_control",error);
    if(ok && !type) *changed=true;
    const char *keys[]={"enabled","lan_proxy","ipv4_proxy","ipv4_dns_hijack","ipv6_proxy","ipv6_dns_hijack"};
    J *on=json_object_new_string("1"),*v4=single(pool->cidr),*v6=*ipv6 ? single(ipv6) : NULL;
    for(size_t i=0;ok && i<(*ipv6 ? 6u : 4u);i++) ok=option(uci,name,"proxy",keys[i],on,changed,error);
    const char *acl[]={"enabled","dns","proxy"};
    for(size_t i=0;ok && i<3;i++) ok=option(uci,name,vpn_section,acl[i],on,changed,error);
    if(ok) ok=option(uci,name,vpn_section,"ip",v4,changed,error) && option(uci,name,vpn_section,"ip6",v6,changed,error) &&
        option(uci,name,vpn_section,"mac",NULL,changed,error);
    if(ok && !first) { ok=config_reorder(uci,name,vpn_section,0,error); if(ok) *changed=true; }
    json_object_put(on); json_object_put(v4); json_object_put(v6); return ok;
}

typedef enum { SYNC_ERROR, SYNC_RETRY, SYNC_STABLE } Sync;
static bool custom_device(const char *data) {
    for(const char *p=data;p && *p;) {
        const char *end=strchr(p,'\n'); if(!end) end=p+strlen(p);
        while(p<end && isspace((unsigned char)*p)) p++;
        if(end-p>=6 && !memcmp(p,"device",6)) {
            p+=6; while(p<end && isspace((unsigned char)*p)) p++;
            if(p<end && *p=='=') return true;
        }
        p=*end ? end+1 : end;
    }
    return false;
}
static bool wait_proxy(const char *name,Error *error) {
    uint64_t start=monotonic_ms();
    for(unsigned i=0;i<30 && monotonic_ms()-start<30000;i++) {
        if(proxy_ready(name,true)) return true;
        delay_ms(1000);
    }
    return fail(error,"guard_proxy_failed");
}
static bool proxy_backup(const char *name,const char *suffix,const File *file,Error *error) {
    Text path={0}; text_format(&path,"/etc/ocserv/easy-backup/%s%s",name,suffix);
    bool ok=file_keep(path.data,file->data,file->length,FILE_LIMIT,error); text_free(&path); return ok;
}
static Sync connect_ingress(Snapshot *snapshot,const ProxyProvider *provider,J *settings,Error *error) {
    Pool pool={0}; File config={0},before={0},after={0}; Text path={0};
    J *validated=NULL; char version[64]; Sync result=SYNC_ERROR;
    if(!service_version(version,error)) goto done;
    if(!service_version_supported(version)) { fail(error,"upgrade_required"); goto done; }
    if(custom_device(snapshot->extra.data)) { fail(error,"custom_override"); goto done; }
    const char *name=provider->name,*template_id=str_eq(name,"nikki") ? "nikki_template" : "momo_template";
    if(!config_pending("ocserv",error) || !config_pending(name,error)) goto done;
    validated=settings_validate(settings,error); if(!validated) goto done;
    J *values=member(validated,"settings");
    if(!pool4(string_value(member(values,"ipaddr")),string_value(member(values,"netmask")),&pool,error)) goto done;
    text_format(&path,"/etc/config/%s",name);
    if(!file_read(path.data,FILE_LIMIT,&config,error) || !config.exists || !config_import(&snapshot->uci,name,&config,error)) goto done;
    text_free(&path); text_format(&path,"/etc/%s/ucode/hijack.ut",name);
    if(!file_read(path.data,FILE_LIMIT,&before,error)) goto done;
    if(before.exists && memchr(before.data,0,before.length)) { fail(error,"guard_proxy_template"); goto done; }
    after.data=proxy_template(before.data,false,error); if(!after.data) goto done;
    after.length=strlen(after.data); after.exists=true;
    bool uci_changed=false,template_changed=!file_equal(&before,&after);
    /* Recheck that the imported snapshot still refers to the live provider. */
    if(proxy_detect_live(&snapshot->uci,NULL,error)!=provider) goto done;
    if(!proxy_ingress_config(&snapshot->uci,provider,&pool,string_member(values,"ip6addr",""),&uci_changed,error)) goto done;
    if(!uci_changed && !template_changed) { result=proxy_ready(name,true) ? SYNC_STABLE : SYNC_RETRY; goto done; }
    if(!snapshot_current(snapshot,error) || !transaction_begin_checked(snapshot,true,false,error)) goto done;
    guard_log_event("proxy_connect","start");
    bool ok=proxy_backup(name,".uci",&config,error) && proxy_backup(name,"-hijack.ut",&before,error) &&
        journal_mark(&snapshot->journal,"proxy",name,error) &&
        (!template_changed || transaction_commit_from(snapshot,template_id,&before,&after,error)) &&
        (!uci_changed || transaction_commit_config(snapshot,name,&config,error));
    if(ok && !service_command(name,90,"restart",error)) { error->code="guard_proxy_failed"; ok=false; }
    if(ok) ok=wait_proxy(name,error);
    if(!ok) { transaction_abort(snapshot,error); goto done; }
    if(!transaction_finish(snapshot,error)) goto done;
    guard_log_event("proxy_connect","completed"); result=SYNC_STABLE;
done:
    if(result==SYNC_ERROR && !error->code) fail(error,"guard_proxy_failed");
    file_free(&config); file_free(&before); file_free(&after); text_free(&path); json_object_put(validated);
    return result;
}
static Sync sync_once(Error *error) {
    if(!service_running()) return SYNC_STABLE;
    int lock=lease_acquire(WORK_ROOT "/lock",1,0,error);
    if(lock<0) return str_eq(error->code,"busy") ? SYNC_RETRY : SYNC_ERROR;
    J *guard=NULL,*settings=NULL; Snapshot snapshot={0}; Sync result=SYNC_ERROR;
    if(!maintenance_state_clear(error) || !guard_state_load(GUARD_ROOT,&guard,error)) goto done;
    if(guard || !service_running()) { result=SYNC_STABLE; goto done; }
    if(!transaction_recover(false,error) || !snapshot_open(&snapshot,error)) goto done;
    if((member(snapshot.config,"auth") && !field_eq(snapshot.config,"auth","plain")) || field_eq(snapshot.config,"proxy_arp","1")) {
        result=SYNC_STABLE; goto done;
    }
    bool accounts=field_eq(snapshot.config,"account_policy","1");
    if(accounts && field_eq(snapshot.config,"proxy_mode","gateway")) { result=SYNC_STABLE; goto done; }
    const ProxyProvider *selected=proxy_select_live(&snapshot.uci,NULL,error);
    if(!selected) {
        if(!error->code && accounts) fail(error,"access_requires_proxy");
        result=error->code ? SYNC_ERROR : SYNC_STABLE; goto done;
    }
    if(!selected->enabled_option) { fail(error,"guard_proxy_unsupported"); goto done; }
    settings=settings_read(snapshot.config,snapshot.dns,snapshot.routes);
    if(accounts) {
        J *policy=proxy_plan(&snapshot.uci,settings,NULL,NULL,error);
        if(!policy || !field_eq(policy,"name",selected->name)) fail(error,"access_requires_proxy");
        else if(!proxy_matches(&snapshot.uci,policy)) fail(error,"access_proxy_acl_conflict");
        else result=proxy_ready(selected->name,true) ? SYNC_STABLE : SYNC_RETRY;
        json_object_put(policy);
    } else if(!selected->ingress) result=SYNC_STABLE;
    else {
        const ProxyProvider *live=proxy_detect_live(&snapshot.uci,NULL,error);
        if(live==selected) result=connect_ingress(&snapshot,selected,settings,error);
        else if(str_eq(error->code,"guard_requires_proxy")) result=SYNC_RETRY;
    }
done:
    json_object_put(guard); json_object_put(settings); snapshot_close(&snapshot); lease_release(lock); return result;
}
bool proxy_lifecycle_sync(Error *error) {
    uint64_t start=monotonic_ms();
    for(unsigned i=0;i<30 && monotonic_ms()-start<30000;i++) {
        *error=(Error){0}; Sync result=sync_once(error);
        if(result==SYNC_STABLE) return true;
        if(result==SYNC_ERROR) { guard_log_event("proxy_connect",error->code); return false; }
        delay_ms(1000);
    }
    error->code="guard_proxy_failed"; guard_log_event("proxy_connect",error->code); return false;
}
