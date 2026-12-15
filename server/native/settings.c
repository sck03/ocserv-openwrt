/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "policy.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { const char *name,*value,*error; unsigned min,max; bool flag; } Field;
static const Field fields[]={
    {"budget_upload_kbps","0","invalid_budget_upload_kbps",0,1000000,false},
    {"budget_download_kbps","0","invalid_budget_download_kbps",0,1000000,false},
    {"upload_kbps","0","invalid_upload_kbps",0,1000000,false},
    {"download_kbps","0","invalid_download_kbps",0,1000000,false},
    {"port","10443","invalid_port",1,65535,false},
    {"udp_port","",NULL,0,0,false},
    {"max_clients","32","invalid_max_clients",1,4096,false},
    {"max_same","1","invalid_max_same",1,64,false},
    {"dpd","60","invalid_dpd",10,3600,false},
    {"udp","1",NULL,0,0,true}, {"compression","0",NULL,0,0,true},
    {"listen_mptcp","0",NULL,0,0,true}, {"cisco_compat","1",NULL,0,0,true},
    {"predictable_ips","1",NULL,0,0,true}, {"ping_leases","0",NULL,0,0,true},
    {"ipaddr","10.77.0.0",NULL,0,0,false}, {"netmask","255.255.255.0",NULL,0,0,false},
    {"ip6addr","",NULL,0,0,false}, {"default_domain","",NULL,0,0,false},
    {"easy_public_url","",NULL,0,0,false},
    {"server_cert","/etc/ocserv/server-cert.pem",NULL,0,0,false},
    {"server_key","/etc/ocserv/server-key.pem",NULL,0,0,false},
    {"account_policy","0",NULL,0,0,true},
    {"proxy_ipaddr","10.78.0.0",NULL,0,0,false}, {"proxy_netmask","255.255.255.0",NULL,0,0,false},
    {"home_network","",NULL,0,0,false}, {"direct_gateway","",NULL,0,0,false},
    {"direct_dns","",NULL,0,0,false}, {"proxy_mode","auto",NULL,0,0,false},
    {"proxy_gateway","",NULL,0,0,false}, {"proxy_dns","",NULL,0,0,false}
};
static const char *get(J *value,const char *key) { return string_member(value,key,""); }
static unsigned number(J *value,const char *key) { return (unsigned)strtoul(get(value,key),NULL,10); }
J *settings_defaults(void) {
    J *out=json_object_new_object();
    for(size_t i=0;i<sizeof(fields)/sizeof(*fields);i++) put_string(out,fields[i].name,fields[i].value);
    return out;
}
J *settings_read(J *config,J *dns,J *routes) {
    J *out=settings_defaults(),*dns_values=json_object_new_array(),*route_values=json_object_new_array();
    for(size_t i=0;i<sizeof(fields)/sizeof(*fields);i++) {
        J *value=member(config,fields[i].name);
        if(value) json_object_object_add(out,fields[i].name,json_clone(value));
    }
    size_t dns_count=json_object_is_type(dns,json_type_array) ? json_object_array_length(dns) : 0;
    size_t route_count=json_object_is_type(routes,json_type_array) ? json_object_array_length(routes) : 0;
    for(size_t i=0;i<dns_count;i++) {
        const char *ip=get(json_object_array_get_idx(dns,i),"ip");
        if(*ip) json_object_array_add(dns_values,json_object_new_string(ip));
    }
    for(size_t i=0;i<route_count;i++) {
        J *row=json_object_array_get_idx(routes,i);const char *ip=get(row,"ip");
        if(*ip) { Text text={0};text_format(&text,"%s/%s",ip,get(row,"netmask"));json_object_array_add(route_values,json_object_new_string(text.data));text_free(&text); }
    }
    put_string(out,"route_mode",json_object_array_length(route_values) ? "split" : "all");
    json_object_object_add(out,"dns",dns_values);json_object_object_add(out,"routes",route_values);
    return out;
}
J *dns_validate(const char *host,const char *ipv6_pool,J *addresses,Error *error) {
    if(!array_limit(addresses,SETTINGS_DNS_LIMIT)||!json_object_array_length(addresses)) { fail(error,"invalid_dns");return NULL; }
    J *out=json_object_new_array();bool has_ipv4=false;
    for(size_t i=0;i<json_object_array_length(addresses);i++) {
        const char *address=string_value(json_object_array_get_idx(addresses,i));uint32_t v4;uint8_t v6[16];
        bool is4=ipv4(address,&v4);
        if(!((is4&&v4&&v4<UINT32_C(0xe0000000)&&(v4>>24)!=127)||(ipv6(address,v6)&&unicast6(v6)))) { fail(error,"invalid_dns");break; }
        if(address_equal(address,host)) { fail(error,"dns_is_endpoint");break; }
        for(size_t j=0;j<i;j++) if(address_equal(address,string_value(json_object_array_get_idx(addresses,j)))) { fail(error,"duplicate_dns");break; }
        if(error->code) break;
        has_ipv4=has_ipv4||is4;J *row=json_object_new_object();put_string(row,"ip",address);json_object_array_add(out,row);
    }
    if(!error->code&&!*ipv6_pool&&!has_ipv4) fail(error,"ipv4_dns_required");
    if(error->code) { json_object_put(out);return NULL; }
    return out;
}
static bool split_network(const char *value,char address[100],const char **mask) {
    if(!plain_text(value,100)) return false;
    const char *slash=strchr(value,'/');
    if(!slash||slash==value||!slash[1]||strchr(slash+1,'/')) return false;
    size_t length=(size_t)(slash-value);if(length>=100) return false;
    memcpy(address,value,length);address[length]=0;*mask=slash+1;return true;
}
bool access_validate(J *settings,const char *route_mode,Pool pools[3],Error *error) {
    const char *mode=get(settings,"proxy_mode");
    if(strcmp(mode,"auto")&&strcmp(mode,"gateway")) return fail(error,"invalid_proxy_mode");
    const char *enabled=get(settings,"account_policy");
    if(strcmp(enabled,"0")&&strcmp(enabled,"1")) return fail(error,"invalid_settings");
    if(strcmp(enabled,"1")) return true;
    if(*get(settings,"ip6addr")||strcmp(route_mode,"all")) return fail(error,"access_requires_ipv4_full_tunnel");
    char address[100];const char *mask;
    if(!split_network(get(settings,"home_network"),address,&mask)) return fail(error,"invalid_pool");
    if(!pool4(address,mask,&pools[2],error)||!pool4(get(settings,"ipaddr"),get(settings,"netmask"),&pools[0],error)||
        !pool4(get(settings,"proxy_ipaddr"),get(settings,"proxy_netmask"),&pools[1],error)) return false;
    if(pools_overlap(&pools[0],&pools[1])||pools_overlap(&pools[0],&pools[2])||pools_overlap(&pools[1],&pools[2])) return fail(error,"access_pool_overlap");
    if(!pool_contains(&pools[2],get(settings,"direct_gateway"))||!pool_contains(&pools[2],get(settings,"direct_dns"))) return fail(error,"access_invalid_gateway_dns");
    if(!strcmp(mode,"gateway")&&(!pool_contains(&pools[2],get(settings,"proxy_gateway"))||!pool_contains(&pools[2],get(settings,"proxy_dns")))) return fail(error,"access_invalid_proxy_gateway");
    char normalized[16];mask4(pools[1].prefix,normalized);put_string(settings,"proxy_netmask",normalized);
    put_string(settings,"home_network",pools[2].cidr);return true;
}
J *capacity_describe(J *settings,Error *error) {
    Pool pools[2];
    if(!pool4(get(settings,"ipaddr"),get(settings,"netmask"),&pools[0],error)) return NULL;
    unsigned count=!strcmp(get(settings,"account_policy"),"1") ? 2 : 1;
    if(count==2&&!pool4(get(settings,"proxy_ipaddr"),get(settings,"proxy_netmask"),&pools[1],error)) return NULL;
    J *out=json_object_new_object();uint64_t total=0;
    for(unsigned i=0;i<count;i++) {
        J *row=json_object_new_object();uint32_t clients=pools[i].last-pools[i].first-2;total+=clients;
        put_string(row,"cidr",pools[i].cidr);put_int(row,"clients",clients);
        json_object_object_add(out,i ? "proxy" : "direct",row);
    }
    put_int(out,"total",(int64_t)total);return out;
}
J *bandwidth_plan(J *settings,Error *error) {
    uint64_t limit;
    if(!decimal(get(settings,"max_clients"),4096,&limit)||!limit) { fail(error,"invalid_max_clients");return NULL; }
    const char *directions[]={"upload","download"};J *out=json_object_new_object();
    for(unsigned i=0;i<2;i++) {
        char key[32];uint64_t rate,budget;
        snprintf(key,sizeof(key),"%s_kbps",directions[i]);
        if(!decimal(string_member(settings,key,"0"),1000000,&rate)) { fail(error,"invalid_settings");break; }
        snprintf(key,sizeof(key),"budget_%s_kbps",directions[i]);
        if(!decimal(string_member(settings,key,"0"),1000000,&budget)) { fail(error,"invalid_settings");break; }
        uint64_t bytes=rate*125;
        if(budget) { uint64_t share=budget*125/limit;if(share<125) { fail(error,"bandwidth_budget_too_small");break; }if(!bytes||share<bytes) bytes=share; }
        J *row=json_object_new_object();put_int(row,"bytes_per_second",(int64_t)bytes);
        json_object_object_add(row,"kbps",json_object_new_double((double)bytes/125));
        json_object_object_add(row,"aggregate_kbps",json_object_new_double((double)bytes*(double)limit/125));
        put_int(row,"budget_kbps",(int64_t)budget);json_object_object_add(out,directions[i],row);
    }
    if(error->code) { json_object_put(out);return NULL; }return out;
}
static bool certificate_path(const char *value) {
    if(*value!='/'||!value[1]||strspn(value,"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._/-")!=strlen(value)||strstr(value,"/../")) return false;
    size_t n=strlen(value);return n<3||strcmp(value+n-3,"/..");
}
static J *routes_validate(J *input,bool enabled,Error *error) {
    if(!array_limit(input,SETTINGS_ROUTE_LIMIT)||!json_object_array_length(input)) { fail(error,"invalid_routes");return NULL; }
    J *out=json_object_new_array();
    for(size_t i=0;i<json_object_array_length(input);i++) {
        const char *value=string_value(json_object_array_get_idx(input,i)),*mask;
        char address[100],normalized[16];uint32_t v4;unsigned prefix;
        if(!split_network(value,address,&mask)) { fail(error,"invalid_routes");break; }
        if(ipv4(address,&v4)) {
            if(!prefix4(mask,&prefix)||(prefix<32&&(v4&((UINT64_C(1)<<(32-prefix))-1)))) { fail(error,"invalid_routes");break; }
            mask4(prefix,normalized);
        } else {
            uint8_t v6[16];uint64_t p;
            if(!ipv6(address,v6)||!decimal(mask,128,&p)||!network6(v6,(unsigned)p)) { fail(error,"invalid_routes");break; }
            if(!enabled) { fail(error,"route_needs_ipv6");break; }
            snprintf(normalized,sizeof(normalized),"%u",(unsigned)p);
        }
        bool exists=false;
        for(size_t j=0;j<json_object_array_length(out);j++) {
            J *row=json_object_array_get_idx(out,j);
            if(address_equal(get(row,"ip"),address)&&!strcmp(get(row,"netmask"),normalized)) exists=true;
        }
        if(!exists) { J *row=json_object_new_object();put_string(row,"ip",address);put_string(row,"netmask",normalized);json_object_array_add(out,row); }
    }
    if(error->code) { json_object_put(out);return NULL; }return out;
}
bool settings_confirm_restart(J *request,bool running,char **candidate,Error *error) {
    if(!candidate) return fail(error,"bad_request");
    J *confirmation=member(request,"allow_restart");
    if(!running || (json_object_is_type(confirmation,json_type_boolean) && json_object_get_boolean(confirmation))) return true;
    free(*candidate); *candidate=NULL;
    return fail(error,"restart_confirmation_required");
}
J *settings_validate(J *input,Error *error) {
    return settings_validate_plan(input,NULL,error);
}
J *settings_validate_plan(J *input,J *plan,Error *error) {
    if(!json_object_is_type(input,json_type_object)) { fail(error,"bad_request");return NULL; }
    J *out=settings_defaults(),*dns=NULL,*routes=NULL,*capacity=NULL,*bandwidth=NULL;
    json_object_object_foreach(input,key,value) {
        (void)value;
        if(!member(out,key)&&strcmp(key,"dns")&&strcmp(key,"routes")&&strcmp(key,"route_mode")) { fail(error,"invalid_settings");goto cleanup; }
    }
    for(size_t i=0;i<sizeof(fields)/sizeof(*fields);i++) {
        const Field *field=&fields[i];J *source=member(input,field->name);
        const char *value=source ? string_value(source) : field->value;char normalized[32];
        if(!plain_text(value,512)) { fail(error,"invalid_settings");goto cleanup; }
        if(field->error) {
            uint64_t n;if(!decimal(value,field->max,&n)||n<field->min) { fail(error,field->error);goto cleanup; }
            snprintf(normalized,sizeof(normalized),"%u",(unsigned)n);value=normalized;
        } else if(field->flag&&strcmp(value,"0")&&strcmp(value,"1")) { fail(error,"invalid_settings");goto cleanup; }
        put_string(out,field->name,value);
    }
    const char *udp=get(out,"udp_port");uint64_t port;
    if(*udp&&(!decimal(udp,65535,&port)||!port)) { fail(error,"invalid_port");goto cleanup; }
    if(number(out,"max_same")>number(out,"max_clients")) { fail(error,"invalid_client_limit");goto cleanup; }
    Pool pool;
    if(!pool4(get(out,"ipaddr"),get(out,"netmask"),&pool,error)) goto cleanup;
    char mask[16];mask4(pool.prefix,mask);put_string(out,"netmask",mask);
    const char *ip6=get(out,"ip6addr");
    if(*ip6) {
        char address[100];const char *p;uint64_t prefix;uint8_t v6[16];
        if(!split_network(ip6,address,&p)||!ipv6(address,v6)||!unicast6(v6)||!decimal(p,112,&prefix)||prefix<16||!network6(v6,(unsigned)prefix)) { fail(error,"invalid_ipv6_pool");goto cleanup; }
    }
    const char *domain=get(out,"default_domain");
    if(*domain&&!domain_name(domain)) { fail(error,"invalid_domain");goto cleanup; }
    if(!certificate_path(get(out,"server_cert"))||!certificate_path(get(out,"server_key"))) { fail(error,"invalid_certificate_path");goto cleanup; }
    char host[254]="";
    const char *url=get(out,"easy_public_url");
    if(*url) {
        char *normalized=server_url(url,host,error); if(!normalized) goto cleanup;
        put_string(out,"easy_public_url",normalized); free(normalized);
    }
    dns=dns_validate(host,ip6,member(input,"dns"),error);if(!dns) goto cleanup;
    const char *mode=get(input,"route_mode");
    if(strcmp(mode,"all")&&strcmp(mode,"split")) { fail(error,"invalid_route_mode");goto cleanup; }
    routes=!strcmp(mode,"split") ? routes_validate(member(input,"routes"),*ip6!=0,error) : json_object_new_array();
    if(!routes) goto cleanup;
    Pool pools[3];if(!access_validate(out,mode,pools,error)) goto cleanup;
    capacity=capacity_describe(out,error);if(!capacity) goto cleanup;
    if(number(out,"max_clients")>(unsigned)json_object_get_int64(member(capacity,"total"))) { fail(error,"pool_capacity_exceeded");goto cleanup; }
    bandwidth=bandwidth_plan(out,error);if(!bandwidth) goto cleanup;
    if(plan) {
        json_object_object_add(plan,"capacity",capacity); capacity=NULL;
        json_object_object_add(plan,"bandwidth",bandwidth); bandwidth=NULL;
    }
cleanup:
    json_object_put(capacity);json_object_put(bandwidth);
    if(error->code) { json_object_put(out);json_object_put(dns);json_object_put(routes);return NULL; }
    J *result=json_object_new_object();json_object_object_add(result,"settings",out);json_object_object_add(result,"dns",dns);json_object_object_add(result,"routes",routes);return result;
}
