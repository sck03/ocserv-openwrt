/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "policy.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool contains(const char *list,const char *word) {
    size_t length=strlen(word);
    for(const char *p=list;*p;) { const char *end=strchr(p,','); if(!end) end=p+strlen(p); if((size_t)(end-p)==length && !memcmp(p,word,length)) return true; p=*end ? end+1 : end; }
    return false;
}
static bool directives(const char *extra,bool bandwidth,bool access,Error *error) {
    for(const char *p=extra;*p;) {
        const char *end=strchr(p,'\n'); if(!end) end=p+strlen(p);
        while(p<end && isspace((unsigned char)*p)) p++;
        const char *first=p; while(p<end && (isalnum((unsigned char)*p)||*p=='-')) p++;
        size_t length=(size_t)(p-first); char key[128]={0}; if(length<sizeof(key)) memcpy(key,first,length);
        while(p<end && isspace((unsigned char)*p)) p++;
        if(p<end && *p=='=') {
            if(contains("split-dns,tunnel-all-dns",key)) return fail(error,"unsupported_dns_policy");
            if(contains("rx-data-per-sec,tx-data-per-sec,max-clients,max-same-clients,ipv4-network,ipv4-netmask",key)) return fail(error,"custom_override");
            if(bandwidth && contains("config-per-user,config-per-group,default-user-config,default-group-config",key)) return fail(error,"custom_override");
            if(access && contains("config-per-user,config-per-group,connect-script,disconnect-script,default-user-config,default-group-config,ipv6-network,ipv4-network,ipv4-netmask,auth,enable-auth,device,no-route,route,dns,explicit-ipv4,restrict-user-to-routes,append-routes,proxy-proto,ipv6-subnet-prefix",key)) return fail(error,"custom_override");
        }
        if((bandwidth || access) && first<end && *first=='[') return fail(error,"custom_override");
        p=*end ? end+1 : end;
    }
    return true;
}
char *config_render(const char *template,const char *extra,J *config,J *dns,J *routes,const char *domain,Error *error) {
    if(!str_eq(string_member(config,"auth","plain"),"plain")) { fail(error,"plain_auth_required"); return NULL; }
    if(field_eq(config,"proxy_arp","1")) { fail(error,"proxy_arp_managed"); return NULL; }
    J *settings=settings_read(config,dns,routes), *budget=bandwidth_plan(settings,error), *values=json_object_new_object();
    Text output={0}; bool limited=false;
    const char *limit_keys[]={"budget_upload_kbps","budget_download_kbps","upload_kbps","download_kbps"};
    for(size_t i=0;i<4;i++) if(!field_eq(settings,limit_keys[i],"0")) limited=true;
    bool access=field_eq(settings,"account_policy","1");
    if(!budget || !directives(extra,limited,access,error)) goto failed;
    const char *actual_domain=string_member(settings,"default_domain",""); if(!*actual_domain) actual_domain=domain ? domain : "";
    if(*actual_domain && !domain_name(actual_domain)) { fail(error,"invalid_domain"); goto failed; }
    const char *mapping[][2]={{"PORT","port"},{"MAX_CLIENTS","max_clients"},{"MAX_SAME","max_same"},{"DPD","dpd"},{"IPV4ADDR","ipaddr"},{"NETMASK","netmask"},{"IPV6ADDR","ip6addr"},{"SERVER_CERT","server_cert"},{"SERVER_KEY","server_key"}};
    for(size_t i=0;i<sizeof(mapping)/sizeof(mapping[0]);i++) put_string(values,mapping[i][0],string_member(settings,mapping[i][1],""));
    const char *udp=string_member(settings,"udp_port",""); put_string(values,"UDP_PORT",*udp ? udp : string_member(settings,"port",""));
    const char *flags[][2]={{"LISTEN_MPTCP","listen_mptcp"},{"PREDICTABLE_IPS","predictable_ips"},{"CISCO_COMPAT","cisco_compat"},{"PING_LEASES","ping_leases"}};
    for(size_t i=0;i<4;i++) put_string(values,flags[i][0],field_eq(settings,flags[i][1],"1") ? "true" : "false");
    put_string(values,"AUTH","plain[passwd=/var/etc/ocpasswd]"); put_string(values,"DYNDNS","true");
    put_string(values,"DEFAULT_DOMAIN",actual_domain); put_string(values,"ENABLE_DEFAULT_DOMAIN",*actual_domain ? "" : "#");
    put_string(values,"ENABLE_IPV6",field_eq(settings,"ip6addr","") ? "#" : "");
    put_string(values,"UDP",field_eq(settings,"udp","1") ? "" : "#");
    put_string(values,"COMPRESSION",field_eq(settings,"compression","1") ? "" : "#");
    put_string(values,"USER_CONFIG","/var/etc/ocserv-users"); put_string(values,"USER_CONFIG_PREFIX",access ? "" : "#");
    for(size_t i=0;i<2;i++) {
        int64_t speed=json_object_get_int64(member(member(budget,i ? "download" : "upload"),"bytes_per_second"));
        char number[32]; snprintf(number,sizeof(number),"%lld",(long long)speed);
        put_string(values,i ? "DOWNLOAD" : "UPLOAD",number); put_string(values,i ? "ENABLE_DOWNLOAD" : "ENABLE_UPLOAD",speed>0 ? "" : "#");
    }
    json_object_object_foreach(values,key,value) {
        (void)key; const char *text=string_value(value);
        if(!plain_text(text,512) || strpbrk(text,"~&")) { fail(error,"unsafe_config_value"); goto failed; }
    }
    for(const char *p=template;*p;) {
        const char *end=NULL;
        if(*p=='|') { end=p+1; while((*end>='A'&&*end<='Z')||(*end>='0'&&*end<='9')||*end=='_') end++; }
        if(end && end>p+1 && *end=='|') {
            size_t length=(size_t)(end-p-1); char key[128];
            if(length>=sizeof(key)) { fail(error,"unknown_template"); goto failed; }
            memcpy(key,p+1,length); key[length]=0; const char *value=string_value(member(values,key));
            if(!value) { fail(error,"unknown_template"); goto failed; }
            text_add(&output,value); p=end+1;
        } else { char byte[2]={*p++,0}; text_add(&output,byte); }
    }
    text_format(&output,"\n%s\n",extra);
    for(size_t i=0;i<json_object_array_length(routes);i++) {
        J *row=json_object_array_get_idx(routes,i); text_format(&output,"route = %s/%s\n",string_member(row,"ip",""),string_member(row,"netmask",""));
    }
    for(size_t i=0;i<json_object_array_length(dns);i++) text_format(&output,"dns = %s\n",string_member(json_object_array_get_idx(dns,i),"ip",""));
    if(access) text_add(&output,"connect-script = /usr/libexec/ocserv-access\ndisconnect-script = /usr/libexec/ocserv-access\n");
    json_object_put(settings); json_object_put(budget); json_object_put(values); return text_take(&output);
failed:
    json_object_put(settings); json_object_put(budget); json_object_put(values); text_free(&output); return NULL;
}
bool standard_auth(const char *runtime) {
    unsigned count=0;
    for(const char *p=runtime;*p;) {
        const char *end=strchr(p,'\n'); if(!end) end=p+strlen(p);
        while(p<end && isspace((unsigned char)*p)) p++;
        if(end-p>=4 && !memcmp(p,"auth",4)) {
            const char *q=p+4; while(q<end && isspace((unsigned char)*q)) q++;
            if(q<end && *q=='=') {
                q++; while(q<end && isspace((unsigned char)*q)) q++;
                const char expected[]="\"plain[passwd=/var/etc/ocpasswd]\"";
                size_t length=sizeof(expected)-1;
                if((size_t)(end-q)<length || memcmp(q,expected,length)) return false;
                q+=length; while(q<end && isspace((unsigned char)*q)) q++;
                if(q!=end) return false;
                count++;
            }
        }
        p=*end ? end+1 : end;
    }
    return count==1;
}
