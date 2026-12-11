/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "guard_plan.h"
#include "guard_nft.h"
#include "guard_state.h"
#include "route_policy.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { Config *uci; J *ops; } Plan;

static J *raw_file(const File *value) {
    return value->exists ? json_object_new_string_len(value->data ? value->data : "",(int)value->length) : json_object_new_boolean(false);
}
static J *section(const char *type) { J *row=json_object_new_object(); put_string(row,".type",type); return row; }
static J *single(const char *value) {
    J *list=json_object_new_array(); json_object_array_add(list,json_object_new_string(value)); return list;
}
/* Takes ownership of candidate. Keep option-level records where the section
 * is not ours, so unrelated edits can coexist with a later restoration. */
static void change(Plan *p,const char *pkg,const char *id,const char *key,J *candidate) {
    J *row=config_section(p->uci,pkg,id),*before;
    if(key) { before=json_object_get(member(row,key)); json_object_put(row); }
    else { before=row; if(row) json_object_object_del(row,".name"); }
    if(!before) before=json_object_new_boolean(false);
    if(!candidate) candidate=json_object_new_boolean(false);
    if(json_object_equal(before,candidate)) { json_object_put(before); json_object_put(candidate); return; }
    J *op=json_object_new_object(); put_string(op,"package",pkg); put_string(op,"id",id);
    if(key) put_string(op,"key",key);
    json_object_object_add(op,"before",before); json_object_object_add(op,"after",candidate);
    json_object_array_add(p->ops,op);
}
static void option(Plan *p,const char *pkg,const char *id,const char *key,const char *value) {
    change(p,pkg,id,key,value ? json_object_new_string(value) : NULL);
}
static bool new_section(Plan *p,const char *pkg,const char *id,J *row,Error *error) {
    if(config_get(p->uci,pkg,id,NULL,NULL)) { json_object_put(row); return fail(error,"guard_section_conflict"); }
    change(p,pkg,id,NULL,row); return true;
}
static void candidate_file(J *files,const char *path,const File *before,const char *after) {
    J *row=json_object_new_object(); put_string(row,"path",path);
    json_object_object_add(row,"before",raw_file(before)); put_string(row,"after",after); json_object_array_add(files,row);
}
static bool vpn_device(const char *value) { return str_eq(value,"vpns+") || str_eq(value,"vpns*"); }
static J *vpn_networks(Config *uci) {
    J *rows=config_sections(uci,"network","interface"),*names=json_object_new_object();
    for(size_t i=0;i<json_object_array_length(rows);i++) {
        J *row=json_object_array_get_idx(rows,i);
        if(vpn_device(string_value(member(row,"device"))) || vpn_device(string_value(member(row,"ifname"))))
            put_bool(names,string_value(member(row,".name")),true);
    }
    json_object_put(rows); return names;
}
static void strip_vpn_assignment(Plan *p,J *zone,const char *option_name,J *networks) {
    J *value=member(zone,option_name); if(!value) return;
    bool list=json_object_is_type(value,json_type_array),removed=false;
    J *kept=json_object_new_array(); size_t count=list ? json_object_array_length(value) : 1;
    for(size_t i=0;i<count;i++) {
        J *item=list ? json_object_array_get_idx(value,i) : value; const char *name=string_value(item);
        if(name && (networks ? flag(networks,name) : vpn_device(name))) removed=true;
        else json_object_array_add(kept,json_object_get(item));
    }
    if(removed) {
        change(p,"firewall",string_value(member(zone,".name")),option_name,json_object_array_length(kept) ? json_object_get(kept) : NULL);
    }
    json_object_put(kept);
}
static void zone_settings(J *zone) {
    json_object_object_add(zone,"device",single("vpns+"));
    put_string(zone,"input","ACCEPT"); put_string(zone,"output","ACCEPT");
    put_string(zone,"forward","REJECT"); put_string(zone,"mtu_fix","1");
}
static J *port_rule(const char *name,const char *family,const char *protocol,const char *address,unsigned value) {
    J *row=section("rule"); char port[11]; snprintf(port,sizeof(port),"%u",value);
    put_string(row,"name",name); put_string(row,"src","lan"); put_string(row,"proto",protocol);
    put_string(row,"dest_port",port); put_string(row,"target","ACCEPT");
    if(family) put_string(row,"family",family);
    if(address) put_string(row,"dest_ip",address);
    return row;
}
static bool firewall_plan(Plan *p,const GuardInfo *info,Error *error) {
    J *defaults=config_sections(p->uci,"firewall","defaults");
    const char *id=string_value(member(json_object_array_get_idx(defaults,0),".name"));
    if(!id) { json_object_put(defaults); return fail(error,"guard_requires_fw4"); }
    option(p,"firewall",id,"flow_offloading","0"); option(p,"firewall",id,"flow_offloading_hw","0");
    json_object_put(defaults);
    J *rows=config_sections(p->uci,"firewall","zone"),*networks=vpn_networks(p->uci);
    const char *existing=NULL; bool lan=false,ok=true;
    for(size_t i=0;ok && i<json_object_array_length(rows);i++) {
        J *row=json_object_array_get_idx(rows,i);
        if(field_eq(row,"name","lan")) lan=true;
        if(field_eq(row,"name","ocvpn")) {
            if(existing) ok=fail(error,"guard_section_conflict");
            else existing=string_value(member(row,".name"));
        } else {
            strip_vpn_assignment(p,row,"device",NULL); strip_vpn_assignment(p,row,"network",networks);
        }
    }
    if(ok && !lan) ok=fail(error,"guard_requires_lan");
    if(ok) {
        J *zone=json_object_new_object(); zone_settings(zone);
        if(existing) {
            json_object_object_foreach(zone,key,value) { change(p,"firewall",existing,key,json_object_get(value)); }
            json_object_put(zone);
        } else {
            put_string(zone,".type","zone"); put_string(zone,"name","ocvpn");
            ok=new_section(p,"firewall","lansyra_vpn",zone,error);
        }
    }
    json_object_put(rows); json_object_put(networks);
    if(!ok) return false;
    J *fwd=section("forwarding"); put_string(fwd,"src","ocvpn"); put_string(fwd,"dest","lan");
    if(!new_section(p,"firewall","lansyra_vpn_to_lan",fwd,error) ||
       !new_section(p,"firewall","lansyra_ocserv_entry",port_rule("Allow-ocserv-from-LAN","ipv4","tcp",info->lan,info->tcp),error) ||
       !new_section(p,"firewall","lansyra_ocserv_entry6",port_rule("Allow-ocserv-over-IPv6","ipv6","tcp",NULL,info->tcp),error) ||
       (info->udp_enabled && !new_section(p,"firewall","lansyra_ocserv_udp",port_rule("Allow-ocserv-UDP",NULL,"udp",NULL,info->udp),error))) return false;
    J *include=section("include"); put_string(include,"type","nftables"); put_string(include,"path",GUARD_RULE_FILE);
    put_string(include,"position","ruleset-prepend"); put_string(include,"enabled","1");
    return new_section(p,"firewall","lansyra_guard",include,error);
}
static bool ocserv_plan(Plan *p,const GuardInfo *info,Error *error) {
    if(!str_eq(config_get(p->uci,"ocserv","config",NULL,NULL),"ocserv")) return fail(error,"unknown_schema");
    char mask[16]; mask4(info->pool.prefix,mask);
    option(p,"ocserv","config","zone","ocvpn"); option(p,"ocserv","config","ipaddr",info->pool.address);
    option(p,"ocserv","config","netmask",mask);
    if(info->accounts) return true;
    option(p,"ocserv","config","ip6addr",NULL);
    if(config_get(p->uci,"ocserv","lansyra_guard_dns",NULL,NULL)) return fail(error,"guard_section_conflict");
    const char *const types[]={"dns","routes"};
    for(size_t k=0;k<2;k++) {
        J *rows=config_sections(p->uci,"ocserv",types[k]);
        for(size_t i=0;i<json_object_array_length(rows);i++) {
            J *row=json_object_array_get_idx(rows,i); change(p,"ocserv",string_value(member(row,".name")),NULL,NULL);
        }
        json_object_put(rows);
    }
    J *dns=section("dns"); put_string(dns,"ip",info->dns);
    return new_section(p,"ocserv","lansyra_guard_dns",dns,error);
}
static bool proxy_plan_guard(Plan *p,const GuardInfo *info,const File *source,J *files,Error *error) {
    const char *name=info->proxy->name,*pool=info->pool.cidr;
    if(!info->proxy->ingress) {
        if(!config_get(p->uci,name,"config",NULL,NULL)) return fail(error,"guard_requires_proxy");
        option(p,name,"config","lan_ac_mode","1"); change(p,name,"config","lan_ac_white_ips",single(pool));
        option(p,name,"config","lan_ac_white_macs",NULL); option(p,name,"config","enable_redirect_dns","2"); return true;
    }
    if(!config_get(p->uci,name,"proxy",NULL,NULL)) return fail(error,"guard_proxy_mode");
    char *template=proxy_template(source->exists ? source->data : NULL,false,error);
    if(!template) return false;
    const char *path=str_eq(name,"nikki") ? "/etc/nikki/ucode/hijack.ut" : "/etc/momo/ucode/hijack.ut";
    candidate_file(files,path,source,template); free(template);
    const char *const keys[]={"enabled","lan_proxy","ipv4_proxy","ipv4_dns_hijack"};
    for(size_t i=0;i<sizeof(keys)/sizeof(keys[0]);i++) option(p,name,"proxy",keys[i],"1");
    option(p,name,"proxy","lan_inbound_interface",NULL);
    J *rows=config_sections(p->uci,name,"lan_access_control");
    for(size_t i=0;i<json_object_array_length(rows);i++) {
        J *row=json_object_array_get_idx(rows,i); option(p,name,string_value(member(row,".name")),"enabled","0");
    }
    json_object_put(rows);
    J *acl=section("lan_access_control"); put_string(acl,"enabled","1"); put_string(acl,"dns","1"); put_string(acl,"proxy","1");
    json_object_object_add(acl,"ip",single(pool)); return new_section(p,name,"lansyra_guard",acl,error);
}
static bool managed_directive(const char *start,const char *end) {
    static const char *const keys[]={"listen-host","dns","route","no-route","tunnel-all-dns","device","ipv4-network","ipv4-netmask","ipv6-network"};
    while(start<end && (*start==' ' || *start=='\t')) start++;
    const char *key_end=start;
    while(key_end<end && ((*key_end>='a'&&*key_end<='z') || (*key_end>='0'&&*key_end<='9') || *key_end=='-')) key_end++;
    const char *eq=key_end; while(eq<end && (*eq==' ' || *eq=='\t')) eq++;
    if(eq==end || *eq!='=') return false;
    size_t length=(size_t)(key_end-start);
    for(size_t i=0;i<sizeof(keys)/sizeof(keys[0]);i++) if(strlen(keys[i])==length && !memcmp(start,keys[i],length)) return true;
    return false;
}
static char *local_settings(const File *before,const GuardInfo *info) {
    Text out={0}; const char *line=before->exists ? before->data : "";
    for(;;) {
        const char *end=strchr(line,'\n'); size_t n=end ? (size_t)(end-line) : strlen(line);
        if(!managed_directive(line,line+n)) text_format(&out,"%.*s\n",(int)n,line);
        if(!end) break;
        line=end+1;
    }
    text_add(&out,"# Managed by the VPN-only switch; restored when disabled.\n");
    if(!info->accounts) text_format(&out,"route = default\nroute = %s/%s\n",info->lan_network,info->lan_mask);
    return text_take(&out);
}
static bool typed_pool(const Pool *value) {
    char mask[16]; Pool verified={0}; Error ignored={0};
    if(value->prefix<8 || value->prefix>30) return false;
    mask4(value->prefix,mask);
    return pool4(value->address,mask,&verified,&ignored) && str_eq(value->cidr,verified.cidr);
}
static bool rule_values(const GuardInfo *info) {
    if(!device_valid(info->device) || !ipv4(info->lan,NULL) || !ipv4(info->admin,NULL) || !ipv4(info->dns,NULL) || !ipv4(info->lan_network,NULL) ||
       !ipv4(info->lan_mask,NULL) || !typed_pool(&info->pool) || (info->accounts && !typed_pool(&info->proxy_pool)) ||
       !info->tcp || info->tcp>65535 || !info->udp || info->udp>65535 || !info->management_count || info->management_count>256) return false;
    for(size_t i=0;i<info->management_count;i++) if(!info->management[i] || info->management[i]>65535) return false;
    return true;
}
static char *firewall_rules(const char *source,const GuardInfo *info,const char *owner,Error *error) {
    Text admins={0},pools={0},out={0}; char tcp[11],udp[11]; bool ok=true;
    snprintf(tcp,sizeof(tcp),"%u",info->tcp); snprintf(udp,sizeof(udp),"%u",info->udp);
    for(size_t i=0;i<info->management_count;i++) text_format(&admins,"%s%u",i ? ", " : "",info->management[i]);
    if(info->accounts) text_format(&pools,"{ %s, %s }",info->pool.cidr,info->proxy_pool.cidr);
    else text_add(&pools,info->pool.cidr);
    const char *const keys[]={"LAN_DEVICE","LAN_ADDRESS","ADMIN_ADDRESS","VPN_POOL","VPN_DNS","VPN_TCP_PORT","VPN_UDP_PORT","ADMIN_PORTS","UDP_PREFIX","VPN_LOCAL_PREFIX"};
    const char *const values[]={info->device,info->lan,info->admin,pools.data,info->dns,tcp,udp,admins.data,info->udp_enabled ? "" : "# ",info->accounts ? "# " : ""};
    unsigned seen=0; const char *at,*next=source;
    while(ok && (at=strchr(next,'@'))) {
        const char *end=strchr(at+1,'@');
        if(!end) { ok=false; break; }
        size_t n=(size_t)(end-at-1),index=0;
        for(;index<sizeof(keys)/sizeof(keys[0]);index++) if(strlen(keys[index])==n && !memcmp(keys[index],at+1,n)) break;
        if(index==sizeof(keys)/sizeof(keys[0])) { ok=false; break; }
        text_format(&out,"%.*s%s",(int)(at-next),next,values[index]); seen|=1u<<index; next=end+1;
        if(out.length>FILE_LIMIT) ok=false;
    }
    if(ok) text_add(&out,next);
    text_free(&pools); text_free(&admins);
    if(!ok || out.length>FILE_LIMIT || seen!=(1u<<(sizeof(keys)/sizeof(keys[0])))-1) { text_free(&out); fail(error,"guard_state_invalid"); return NULL; }
    if(owner) {
        /* If a firewall reload reconstructs the table, retain its marker. */
        static const char start[]="\ntable inet " GUARD_TABLE " {\n";
        const char *line=strstr(out.data,start);
        if(!line || strstr(line+sizeof(start)-1,start)) { text_free(&out); fail(error,"guard_state_invalid"); return NULL; }
        const char *tail=line+sizeof(start)-1;
        Text marked={0};
        text_format(&marked,"%.*s    comment \"%s%s\";\n%s",(int)(tail-out.data),out.data,GUARD_OWNER_PREFIX,owner,tail);
        text_free(&out); out=marked;
    }
    return text_take(&out);
}
static bool text_source(const File *value) {
    return !value->exists || (value->data && value->length<=FILE_LIMIT && strnlen(value->data,value->length+1)==value->length);
}
J *guard_make_plan(const GuardPlanSource *source,const GuardInfo *info,const char *token,uint64_t now,Error *error) {
    if(!source || !source->uci || !info || !json_object_is_type(source->before,json_type_object) || !token) {
        fail(error,"guard_state_invalid"); return NULL;
    }
    if(!source->was_running) { fail(error,"guard_requires_ocserv"); return NULL; }
    if(source->rule_exists || !source->rule_template.exists) { fail(error,"guard_section_conflict"); return NULL; }
    if(!info->proxy || !info->proxy->enabled_option || !rule_values(info) || now>INT64_MAX-240u ||
        (source->nft_owner && !guard_nft_owner_valid(source->nft_owner)) ||
        !text_source(&source->local) || !text_source(&source->rule_template) || !text_source(&source->proxy_template)) {
        fail(error,"guard_state_invalid"); return NULL;
    }
    J *state=json_object_new_object(),*details=json_object_new_object(),*files=json_object_new_array();
    Plan plan={.uci=source->uci,.ops=json_object_new_array()};
    put_int(state,"version",5); put_string(state,"phase","queued"); put_bool(state,"started",false); put_bool(state,"was_running",true);
    put_string(state,"token",token); put_int(state,"deadline",(int64_t)(now+240));
    if(source->nft_owner) put_string(state,"nft_owner",source->nft_owner);
    json_object_object_add(state,"info",details); json_object_object_add(state,"before",json_clone(source->before));
    json_object_object_add(state,"ops",plan.ops); json_object_object_add(state,"files",files);
    put_string(details,"proxy",info->proxy->name); put_string(details,"lan",info->lan); put_string(details,"admin",info->admin);
    put_string(details,"pool",info->pool.address); put_int(details,"prefix",info->pool.prefix);
    put_bool(details,"udp_enabled",info->udp_enabled); put_bool(details,"account_policy",info->accounts);
    if(info->accounts) put_string(details,"proxy_pool",info->proxy_pool.cidr);
    bool ok=firewall_plan(&plan,info,error) && ocserv_plan(&plan,info,error);
    J *dnsmasq=config_sections(plan.uci,"dhcp","dnsmasq");
    if(ok && !json_object_array_length(dnsmasq)) ok=fail(error,"guard_requires_dnsmasq");
    json_object_put(dnsmasq);
    if(ok) {
        char *local=local_settings(&source->local,info),*rules=firewall_rules(source->rule_template.data,info,source->nft_owner,error);
        if(strlen(local)>FILE_LIMIT) ok=fail(error,"file_too_large");
        if(ok && rules) {
            File absent={0}; candidate_file(files,GUARD_LOCAL_FILE,&source->local,local); candidate_file(files,GUARD_RULE_FILE,&absent,rules);
        } else ok=false;
        free(local); free(rules);
    }
    if(ok && !info->accounts) ok=proxy_plan_guard(&plan,info,&source->proxy_template,files,error);
    if(ok) ok=guard_state_validate(state,error);
    if(ok && strlen(json_object_to_json_string_ext(state,JSON_C_TO_STRING_PLAIN))>GUARD_STATE_LIMIT) ok=fail(error,"file_too_large");
    if(!ok) { json_object_put(state); return NULL; }
    return state;
}
