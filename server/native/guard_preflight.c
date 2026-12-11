/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "guard_preflight.h"
#include "access_runtime.h"
#include "proxy_runtime.h"
#include "route_policy.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void address_text(uint32_t ip,char out[16]) {
    snprintf(out,16,"%u.%u.%u.%u",(unsigned)(ip>>24),(unsigned)((ip>>16)&255),(unsigned)((ip>>8)&255),(unsigned)(ip&255));
}
static bool topology(J *dump,J **lan,J **wan,Error *error) {
    J *rows=member(dump,"interface"); *lan=*wan=NULL;
    if(!array_limit(rows,4096)) return fail(error,"guard_requires_lan");
    for(size_t i=0;i<json_object_array_length(rows);i++) {
        J *row=json_object_array_get_idx(rows,i);
        if(field_eq(row,"interface","lan")) {
            if(*lan) return fail(error,"guard_requires_lan");
            *lan=row;
        } else if(field_eq(row,"interface","wan")) {
            if(*wan || !json_object_is_type(member(row,"up"),json_type_boolean)) return fail(error,"guard_side_router_only");
            *wan=row;
        }
    }
    return (*lan && flag(*lan,"up")) || fail(error,"guard_requires_lan");
}
static bool known_port(GuardInfo *info,const char *raw,Error *error) {
    uint64_t port; if(!decimal(raw,65535,&port) || !port) return true;
    for(size_t i=0;i<info->management_count;i++) if(info->management[i]==port) return true;
    if(info->management_count==sizeof(info->management)/sizeof(info->management[0])) return fail(error,"guard_port_conflict");
    info->management[info->management_count++]=(unsigned)port; return true;
}
static bool http_port(GuardInfo *info,J *value,Error *error) {
    const char *bind=string_value(value),*colon=bind ? strrchr(bind,':') : NULL;
    return known_port(info,colon ? colon+1 : bind,error);
}
static int compare_port(const void *a,const void *b) {
    unsigned x=*(const unsigned *)a,y=*(const unsigned *)b; return (x>y)-(x<y);
}
static bool management_ports(GuardInfo *info,J *http,J *ssh,Error *error) {
    info->management[0]=22; info->management[1]=80; info->management[2]=443; info->management_count=3;
    if(!array_limit(http,4096) || !array_limit(ssh,4096)) return fail(error,"guard_port_conflict");
    const char *const keys[]={"listen_http","listen_https"};
    for(size_t i=0;i<json_object_array_length(http);i++) for(size_t k=0;k<2;k++) {
        J *value=member(json_object_array_get_idx(http,i),keys[k]);
        if(json_object_is_type(value,json_type_array)) {
            for(size_t p=0;p<json_object_array_length(value);p++) if(!http_port(info,json_object_array_get_idx(value,p),error)) return false;
        } else if(!http_port(info,value,error)) return false;
    }
    for(size_t i=0;i<json_object_array_length(ssh);i++)
        if(!known_port(info,string_value(member(json_object_array_get_idx(ssh,i),"Port")),error)) return false;
    for(size_t i=0;i<info->management_count;i++) if(info->management[i]==info->tcp) return fail(error,"guard_port_conflict");
    qsort(info->management,info->management_count,sizeof(info->management[0]),compare_port); return true;
}
static bool parameters(J *settings,J *lan,J *wan,J *http,J *ssh,const char *peer,GuardInfo *info,Error *error) {
    *info=(GuardInfo){0}; uint32_t local,admin; uint64_t prefix=0;
    const char *device=string_member(lan,"l3_device",string_member(lan,"device",NULL));
    J *rows=member(lan,"ipv4-address"),*primary=array_limit(rows,128) ? json_object_array_get_idx(rows,0) : NULL;
    J *mask=member(primary,"mask"); const char *address=string_value(member(primary,"address"));
    if(json_object_is_type(mask,json_type_int)) prefix=json_object_get_uint64(mask);
    else (void)decimal(string_value(mask),30,&prefix);
    if(!device_valid(device) || !ipv4(address,&local) || prefix<8 || prefix>30) return fail(error,"guard_requires_lan");
    uint32_t host=UINT32_MAX>>(unsigned)prefix,network=local&~host; Pool subnet={.first=network,.last=network|host,.prefix=(unsigned)prefix};
    if(!ipv4(peer,&admin) || admin==local || admin<=subnet.first || admin>=subnet.last) return fail(error,"guard_admin_not_lan");
    if(flag(wan,"up")) return fail(error,"guard_side_router_only");
    if(!pool4(string_value(member(settings,"ipaddr")),string_value(member(settings,"netmask")),&info->pool,error)) return false;
    if(pools_overlap(&info->pool,&subnet)) return fail(error,"guard_pool_overlap");
    uint64_t tcp,udp; const char *udp_port=string_member(settings,"udp_port","");
    if(!decimal(string_value(member(settings,"port")),65535,&tcp) || !tcp) return fail(error,"invalid_port");
    if(!*udp_port) udp=tcp;
    else if(!decimal(udp_port,65535,&udp) || !udp) return fail(error,"invalid_port");
    info->tcp=(unsigned)tcp; info->udp=(unsigned)udp; info->udp_enabled=!field_eq(settings,"udp","0");
    info->accounts=field_eq(settings,"account_policy","1");
    snprintf(info->device,sizeof(info->device),"%s",device); address_text(local,info->lan); address_text(admin,info->admin);
    address_text(network,info->lan_network); mask4((unsigned)prefix,info->lan_mask); address_text(info->pool.first+1,info->dns);
    if(!management_ports(info,http,ssh,error)) return false;
    if(info->accounts) {
        Pool pools[3]; char access_device[16],access_address[16];
        if(field_eq(settings,"proxy_mode","gateway")) return fail(error,"guard_requires_adapter");
        if(!access_validate(settings,"all",pools,error) || !access_topology_read(settings,lan,wan,access_device,access_address,error)) return false;
        if(!str_eq(info->lan,access_address)) return fail(error,"access_topology_changed");
        info->proxy_pool=pools[1];
    }
    return true;
}
bool guard_parameters(J *settings,J *interfaces,J *http,J *ssh,const char *peer,GuardInfo *info,Error *error) {
    J *lan,*wan;
    return topology(interfaces,&lan,&wan,error) && parameters(settings,lan,wan,http,ssh,peer,info,error);
}
bool guard_preflight(Snapshot *s,const char *peer,GuardInfo *info,Error *error) {
    if(!ipv4(peer,NULL)) return fail(error,"guard_admin_not_lan");
    if(!s->firewall.exists || access("/sbin/fw4",X_OK) || access("/usr/sbin/nft",X_OK)) return fail(error,"guard_requires_fw4");
    if(field_eq(s->config,"account_policy","1") && field_eq(s->config,"proxy_mode","gateway")) return fail(error,"guard_requires_adapter");
    const ProxyProvider *proxy=proxy_detect_live(&s->uci,NULL,error); if(!proxy) return false;
    if((member(s->config,"auth") && !field_eq(s->config,"auth","plain")) || field_eq(s->config,"proxy_arp","1")) return fail(error,"guard_requires_routed_vpn");
    if(!access_offload_supported(error)) return false;
    if(!config_load(&s->uci,"uhttpd",error) || !config_load(&s->uci,"dropbear",error) || !config_load(&s->uci,"dhcp",error)) return false;
    J *dnsmasq=config_sections(&s->uci,"dhcp","dnsmasq");
    bool has_dnsmasq=json_object_array_length(dnsmasq)>0; json_object_put(dnsmasq);
    if(!has_dnsmasq) return fail(error,"guard_requires_dnsmasq");
    Error ignored={0}; J *dump=bus_call("network.interface","dump",NULL,4000,&ignored);
    J *settings=settings_read(s->config,s->dns,s->routes),*http=config_sections(&s->uci,"uhttpd","uhttpd"),*ssh=config_sections(&s->uci,"dropbear","dropbear");
    bool ok=guard_parameters(settings,dump,http,ssh,peer,info,error);
    if(ok && info->accounts) {
        J *plan=proxy_plan(&s->uci,settings,NULL,NULL,error);
        ok=(plan && field_eq(plan,"name",proxy->name) && proxy_matches(&s->uci,plan)) || fail(error,"access_proxy_acl_conflict");
        json_object_put(plan);
    }
    if(ok) info->proxy=proxy;
    json_object_put(dump); json_object_put(settings); json_object_put(http); json_object_put(ssh);
    return ok;
}
