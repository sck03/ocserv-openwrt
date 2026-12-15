/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "maintenance_network.h"
#include "paths.h"
#include "proxy_config.h"
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static bool absent(const char *path,Error *error) {
    struct stat st;
    if(!lstat(path,&st)) return fail(error,"maintenance_pending");
    return errno==ENOENT || fail(error,"read_failed");
}
bool maintenance_state_clear(Error *error) {
    return absent(UPGRADE_PENDING,error) && absent(INSTALL_PENDING,error) &&
        absent(INSTALL_NETWORK,error) && absent(UNINSTALL_PENDING,error);
}
bool maintenance_can_start(bool boot,Error *error) {
    if(boot) return maintenance_state_clear(error) && absent(TRANSACTION_ROOT "/state.json",error) && absent(GUARD_ROOT "/state.json",error);
    Error pending={0};
    if(maintenance_state_clear(&pending)) return true;
    /* A verified installer may run startup health checks while it still owns
     * the lease. Boot and unrelated starts always fail closed. */
    uint64_t owner=0;
    return (str_eq(pending.code,"maintenance_pending") && str_eq(getenv("LANSYRA_INSTALL_START"),"1") &&
            decimal(getenv("OCSERV_EASY_LOCK_OWNER"),INT_MAX,&owner) &&
            lease_owned_by(MANAGEMENT_LOCK,(pid_t)owner)) || fail(error,pending.code);
}

static J *known_firewall(Error *error) {
    J *settings=settings_defaults(); put_string(settings,"udp","1"); put_string(settings,"account_policy","1");
    J *sections=firewall_sections(settings,error); json_object_put(settings); return sections;
}
bool install_firewall_plan(const File *ocserv,const File *firewall,File *candidate,Error *error) {
    Config config={0}; J *current=NULL,*settings=NULL,*validated=NULL,*reserved=NULL,*dns=NULL,*routes=NULL;
    bool ok=(ocserv->exists && firewall->exists) || fail(error,"read_failed");
    if(ok) ok=config_open(&config,error) && config_import(&config,"ocserv",ocserv,error) && config_import(&config,"firewall",firewall,error);
    if(ok) { current=config_section(&config,"ocserv","config"); ok=field_eq(current,".type","ocserv") || fail(error,"unknown_schema"); }
    if(ok) {
        reserved=known_firewall(error); ok=reserved!=NULL;
        if(ok) { json_object_object_foreach(reserved,key,item) {
            (void)item;
            if(config_get(&config,"firewall",key,NULL,NULL)) ok=fail(error,"firewall_section_conflict");
        } }
    }
    if(ok) {
        dns=config_sections(&config,"ocserv","dns"); routes=config_sections(&config,"ocserv","routes");
        settings=settings_read(current,dns,routes);
        if(field_eq(settings,"account_policy","1")) ok=fail(error,"access_requires_proxy");
        if(ok) { validated=settings_validate(settings,error); ok=validated!=NULL; }
    }
    bool records_changed=false;
    if(ok) ok=firewall_apply(&config,member(validated,"settings"),NULL,&records_changed,error) &&
        (!records_changed || fail(error,"offloading_state_invalid")) && config_export(&config,"firewall",candidate,error);
    json_object_put(dns); json_object_put(routes); json_object_put(reserved); json_object_put(validated); json_object_put(settings); json_object_put(current);
    config_close(&config); return ok;
}
bool install_network_stage(const char *before,const char *output,Error *error) {
    File ocserv={0},firewall={0},candidate={0};
    bool ok=config_pending("ocserv",error) && config_pending("firewall",error) &&
        file_read("/etc/config/ocserv",FILE_LIMIT,&ocserv,error) && file_read(before,FILE_LIMIT,&firewall,error) &&
        install_firewall_plan(&ocserv,&firewall,&candidate,error) && file_write(output,candidate.data,candidate.length,FILE_LIMIT,error);
    file_free(&ocserv); file_free(&firewall); file_free(&candidate); return ok;
}

static bool stage_load(const char *root,const char *name,File *file,Error *error) {
    Text path={0}; text_format(&path,"%s/%s",root,name);
    bool ok=file_read(path.data,FILE_LIMIT,file,error); text_free(&path); return ok;
}
static bool stage_save(const char *root,const char *name,const File *file,Error *error) {
    Text path={0}; text_format(&path,"%s/%s",root,name);
    bool ok=file_write(path.data,file->data,file->length,FILE_LIMIT,error); text_free(&path); return ok;
}
static bool remove_firewall(Config *config,bool *changed,Error *error) {
    J *known=known_firewall(error); if(!known) return false;
    bool ok=true;
    json_object_object_foreach(known,id,expected) {
        J *actual=config_section(config,"firewall",id);
        if(ok && actual) {
            const char *anchors[]={".type","name","src","dest","target","proto","path"};
            for(size_t i=0;i<sizeof(anchors)/sizeof(*anchors);i++) if(member(expected,anchors[i]) &&
                !json_object_equal(member(actual,anchors[i]),member(expected,anchors[i]))) ok=fail(error,"firewall_section_conflict");
            if(ok) { ok=config_delete(config,"firewall",id,NULL,error); *changed=true; }
        }
        json_object_put(actual);
    }
    json_object_put(known);
    J *plan=ok ? offloading_plan(config,false,error) : NULL;
    if(plan && json_object_array_length(member(plan,"writes"))) *changed=true;
    ok=plan && offloading_apply(config,plan,error); json_object_put(plan); return ok;
}
static bool template_read(const char *path,size_t limit,File *out,void *context,Error *error) {
    (void)limit;
    if(str_eq(path,"/etc/nikki/ucode/hijack.ut")) return stage_load(context,"nikki-template",out,error);
    if(str_eq(path,"/etc/momo/ucode/hijack.ut")) return stage_load(context,"momo-template",out,error);
    return fail(error,"bad_request");
}
static bool remove_ingress(Config *config,const char *name,bool *changed,Error *error) {
    J *row=config_section(config,name,"lansyra_vpn"); if(!row) return true;
    bool ok=field_eq(row,".type","lan_access_control") && field_eq(row,"enabled","1") && field_eq(row,"dns","1") && field_eq(row,"proxy","1") &&
        array_limit(member(row,"ip"),1) && json_object_array_length(member(row,"ip"))==1;
    if(ok) { json_object_object_foreach(row,key,value) {
        (void)value;
        if(key[0]!='.' && !str_eq(key,"enabled") && !str_eq(key,"dns") && !str_eq(key,"proxy") &&
            !str_eq(key,"ip") && !str_eq(key,"ip6")) ok=false;
    } }
    json_object_put(row);
    if(!ok) return fail(error,"guard_section_conflict");
    *changed=true; return config_delete(config,name,"lansyra_vpn",NULL,error);
}
static bool uninstall_proxy(Config *config,const ProxyProvider *provider,const char *root,Error *error) {
    const char *name=provider->name;
    File source={0},candidate={0},template={0}; char *replacement=NULL; J *plan=NULL;
    bool ok=stage_load(root,name,&source,error),changed=false; char key[32];
    if(ok && source.exists) {
        ok=config_import(config,name,&source,error);
        if(ok) { plan=proxy_restore_plan(config,provider,template_read,(void *)root,error); ok=!error->code; }
        if(ok && plan) { changed=true; ok=proxy_apply(config,plan,error); }
        if(ok && provider->ingress) ok=remove_ingress(config,name,&changed,error);
        if(ok && changed) ok=config_export(config,name,&candidate,error) && stage_save(root,name,&candidate,error);
    }
    if(ok && provider->ingress) {
        snprintf(key,sizeof(key),"%s-template",name); ok=stage_load(root,key,&template,error);
        if(ok && template.exists && memchr(template.data,0,template.length)) ok=fail(error,"guard_proxy_template");
        const char *planned=string_value(member(member(plan,"file"),"after"));
        const char *base=planned ? planned : template.data;
        if(ok && base && strstr(base,"/* Lansyra VPN ingress */")) { replacement=proxy_template(base,true,error); ok=replacement!=NULL; base=replacement; }
        if(ok && base && !str_eq(base,template.data)) {
            File after={.data=(char *)base,.length=strlen(base),.exists=true}; ok=stage_save(root,key,&after,error);
        }
    }
    json_object_put(plan); file_free(&source); file_free(&candidate); file_free(&template); free(replacement); return ok;
}
bool uninstall_network_stage(const char *directory,Error *error) {
    File ocserv={0},firewall={0},candidate={0}; Config config={0}; bool changed=false;
    bool ok=config_open(&config,error) && stage_load(directory,"ocserv",&ocserv,error) &&
        stage_load(directory,"firewall",&firewall,error) && (firewall.exists || fail(error,"read_failed")) &&
        config_import(&config,"ocserv",&ocserv,error) && config_import(&config,"firewall",&firewall,error) && remove_firewall(&config,&changed,error);
    if(ok && changed) ok=config_export(&config,"firewall",&candidate,error) && stage_save(directory,"firewall",&candidate,error);
    for(size_t i=0;ok && i<MANAGED_PROXY_COUNT;i++) ok=uninstall_proxy(&config,&proxy_providers[i],directory,error);
    file_free(&ocserv); file_free(&firewall); file_free(&candidate); config_close(&config); return ok;
}
