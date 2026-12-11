/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "proxy_config.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Keep the managed adapters first; external providers have no writable recipe. */
const ProxyProvider proxy_providers[PROXY_COUNT]={
    {"openclash","OpenClash","enable","fw4","openclash_dns_redirect","openclash","openclash_mangle",NULL},
    {"nikki","Nikki","enabled","nikki","lan_dns_hijack","lan_redirect","lan_tproxy","lan_inbound_device"},
    {"momo","Momo","enabled","momo","lan_dns_hijack","lan_redirect","lan_tproxy","lan_inbound_device"},
    {.name="passwall",.label="PassWall"},
    {.name="passwall2",.label="PassWall 2"},
    {.name="homeproxy",.label="HomeProxy"},
    {.name="shadowsocksr",.label="SSR Plus+"}
};
const ProxyProvider *proxy_provider(const char *name) {
    for(size_t i=0;i<PROXY_COUNT;i++) if(str_eq(name,proxy_providers[i].name)) return &proxy_providers[i];
    return NULL;
}
static const char *const options[]={"enabled","lan_proxy","ipv4_proxy","ipv4_dns_hijack"};
static const char *const ids[]={"lansyra_accounts_direct","lansyra_accounts_proxy"};
static const char *marker_id="lansyra_accounts";
static const char *conflict="access_proxy_acl_conflict";
static bool binary(J *row,const char *key) { return field_eq(row,key,"0") || field_eq(row,key,"1"); }
/* libuci deletes an option when given an empty string. Encode saved values
 * explicitly so an originally absent option survives export/reload. */
static void prior_save(J *row,const char *key,const char *value) {
    Text encoded={0}; text_format(&encoded,"value:%s",value); put_string(row,key,encoded.data); text_free(&encoded);
}
static const char *prior_get(J *row,const char *key) {
    J *stored=member(row,key); const char *value=string_value(stored);
    if(member(row,"before_format")) return field_eq(row,"before_format","1") && value && !strncmp(value,"value:",6) ? value+6 : NULL;
    /* Shipped Lua persisted raw flags, including empty options on some UCI
     * builds. Only these legacy scalar values can carry forward. */
    if(!stored || (value && !*value)) return "";
    return str_eq(value,"0") || str_eq(value,"1") || str_eq(value,"2") ? value : NULL;
}

const char *proxy_select(Config *config,J *settings,Error *error) {
    const char *enabled=NULL,*owner=NULL;
    bool active=field_eq(settings,"account_policy","1"),gateway=field_eq(settings,"proxy_mode","gateway");
    for(size_t i=0;i<MANAGED_PROXY_COUNT;i++) {
        const ProxyProvider *provider=&proxy_providers[i]; const char *name=provider->name;
        if(!config_load(config,name,error)) return NULL;
        if(str_eq(config_get(config,name,"config",provider->enabled_option,""),"1")) {
            if(active && !gateway && enabled) { fail(error,"guard_proxy_conflict"); return NULL; }
            enabled=name;
        }
        if(config_get(config,name,marker_id,NULL,NULL)) {
            if(owner) { fail(error,conflict); return NULL; }
            owner=name;
        }
    }
    if(!active) return owner;
    if(gateway) { if(owner) fail(error,"access_proxy_changed"); return NULL; }
    if(!enabled) { fail(error,"access_requires_proxy"); return NULL; }
    if(owner && strcmp(owner,enabled)) { fail(error,"access_proxy_changed"); return NULL; }
    return enabled;
}
char *proxy_template(const char *before,bool remove,Error *error) {
    const char *anchor="const lan_inbound_device = ";
    const char *seed="const lan_inbound_device = [\"vpns*\"]; /* Lansyra VPN ingress */";
    const char *empty="const lan_inbound_device = [];";
    const char *found=before ? strstr(before,anchor) : NULL;
    if(!found || strstr(found+strlen(anchor),anchor)) { fail(error,"guard_proxy_template"); return NULL; }
    const char *source,*replacement;
    if(!strncmp(found,seed,strlen(seed))) { source=seed; replacement=remove ? empty : seed; }
    else if(!remove && !strncmp(found,empty,strlen(empty))) { source=empty; replacement=seed; }
    else { fail(error,"guard_proxy_template"); return NULL; }
    Text result={0}; text_format(&result,"%.*s%s%s",(int)(found-before),before,replacement,found+strlen(source));
    return text_take(&result);
}
static J *list_without(J *value,const char *remove) {
    J *out=json_object_new_array();
    if(string_value(value)) {
        if(*string_value(value) && !str_eq(string_value(value),remove)) json_object_array_add(out,json_clone(value));
    } else if(json_object_is_type(value,json_type_array)) {
        for(size_t i=0;i<json_object_array_length(value);i++) {
            J *item=json_object_array_get_idx(value,i);
            if(!str_eq(string_value(item),remove)) json_object_array_add(out,json_clone(item));
        }
    }
    return out;
}
static bool list_add(J *array,const char *value) {
    for(size_t i=0;i<json_object_array_length(array);i++) if(str_eq(string_value(json_object_array_get_idx(array,i)),value)) return false;
    json_object_array_add(array,json_object_new_string(value)); return true;
}
/* IPv6 ACLs cannot intersect the managed IPv4 pools. Malformed IPv4 ACLs
 * fail closed; silently ignoring one could reverse physical-LAN semantics. */
static bool acl_range(const char *text,Pool *range,bool *v6,Error *error) {
    *v6=false;
    if(!text) return fail(error,conflict);
    if(strchr(text,':')) { *v6=true; return true; }
    if(strlen(text)>64) return fail(error,conflict);
    char value[65]; strcpy(value,text); char *sep=strchr(value,'-'); uint32_t first,last;
    if(sep) {
        *sep++=0;
        if(!ipv4(value,&first) || !ipv4(sep,&last) || first>last) return fail(error,conflict);
    } else {
        sep=strchr(value,'/'); if(sep) *sep++=0;
        unsigned prefix;
        if(!ipv4(value,&first) || !prefix4(sep ? sep : "32",&prefix)) return fail(error,conflict);
        uint32_t mask=prefix ? UINT32_MAX<<(32-prefix) : 0;
        first&=mask; last=first|~mask;
    }
    range->first=first; range->last=last; return true;
}
static J *openclash_plan(Config *config,J *settings,Error *error) {
    J *marker=config_section(config,"openclash",marker_id),*row=config_section(config,"openclash","config"),*plan=NULL;
    if(marker) {
        Pool range; bool v6;
        if(!field_eq(marker,".type","lansyra_access") || !binary(marker,"added") || !binary(marker,"home_added") ||
           !prior_get(marker,"dns_before") || !acl_range(string_value(member(marker,"pool")),&range,&v6,error) || v6 ||
           !acl_range(string_value(member(marker,"home")),&range,&v6,error) || v6) goto invalid;
    }
    bool enabled=field_eq(settings,"account_policy","1");
    if(!enabled && !marker) goto done;
    const char *mode=string_member(row,"lan_ac_mode","0");
    if((strcmp(mode,"0") && strcmp(mode,"1")) || (marker && !field_eq(marker,"mode",mode))) goto invalid;
    const char *key=!strcmp(mode,"0") ? "lan_ac_black_ips" : "lan_ac_white_ips";
    plan=json_object_new_object(); put_string(plan,"name","openclash"); put_string(plan,"key",key);
    J *values=list_without(member(row,key),field_eq(marker,"added","1") ? string_member(marker,"pool","") : NULL);
    J *destinations=list_without(member(row,"wan_ac_black_ips"),field_eq(marker,"home_added","1") ? string_member(marker,"home","") : NULL);
    json_object_object_add(plan,"values",values); json_object_object_add(plan,"destinations",destinations);
    const char *dns=string_member(row,"enable_redirect_dns","");
    if(marker && !strcmp(dns,"2")) dns=prior_get(marker,"dns_before");
    put_string(plan,"dns",dns);
    if(enabled) {
        if(!field_eq(row,"enable","1")) { fail(error,"access_requires_proxy"); goto invalid; }
        Pool pools[3]; if(!access_validate(settings,"all",pools,error)) goto invalid;
        const Pool *forbidden=&pools[!strcmp(mode,"0") ? 1 : 0];
        for(size_t i=0;i<json_object_array_length(values);i++) {
            Pool interval; bool v6;
            if(!acl_range(string_value(json_object_array_get_idx(values,i)),&interval,&v6,error) || (!v6 && pools_overlap(&interval,forbidden))) goto invalid;
        }
        const char *pool=pools[!strcmp(mode,"0") ? 0 : 1].cidr,*home=string_member(settings,"home_network","");
        J *owned=json_object_new_object(); json_object_object_add(plan,"marker",owned);
        put_string(owned,".type","lansyra_access"); put_string(owned,"before_format","1"); put_string(owned,"mode",mode); put_string(owned,"pool",pool);
        put_string(owned,"added",list_add(values,pool) ? "1" : "0"); put_string(owned,"home",home);
        put_string(owned,"home_added",list_add(destinations,home) ? "1" : "0"); prior_save(owned,"dns_before",dns); put_string(plan,"dns","2");
    }
    goto done;
invalid:
    fail(error,conflict); json_object_put(plan); plan=NULL;
done:
    json_object_put(marker); json_object_put(row); return plan;
}
static J *access_section(const char *pool,bool proxy) {
    J *section=json_object_new_object(),*addresses=json_object_new_array();
    json_object_array_add(addresses,json_object_new_string(pool)); json_object_object_add(section,"ip",addresses);
    put_string(section,".type","lan_access_control"); put_string(section,"enabled","1");
    put_string(section,"dns",proxy ? "1" : "0"); put_string(section,"proxy",proxy ? "1" : "0"); return section;
}
static bool read_file(const char *path,size_t limit,File *file,void *context,Error *error) { (void)context; return file_read(path,limit,file,error); }
static J *ucode_plan(Config *config,J *settings,const char *name,FileReader read,void *context,Error *error) {
    J *marker=config_section(config,name,marker_id),*row=config_section(config,name,"proxy"),*plan=NULL;
    File before={0}; char *base=NULL;
    if(marker) {
        if(!field_eq(marker,".type","lansyra_access") || !string_value(member(marker,"direct")) || !string_value(member(marker,"proxy")) ||
           !string_value(member(marker,"home")) || !binary(marker,"home_added") || !binary(marker,"template_added")) goto invalid;
        for(size_t i=0;i<4;i++) { char key[40]; snprintf(key,sizeof(key),"before_%s",options[i]); if(!prior_get(marker,key)) goto invalid; }
    }
    for(size_t i=0;i<2;i++) {
        J *actual=config_section(config,name,ids[i]),*expected=marker ? access_section(string_member(marker,i ? "proxy" : "direct",""),i!=0) : NULL;
        bool same=section_equal(actual,expected); json_object_put(actual); json_object_put(expected); if(!same) goto invalid;
    }
    bool enabled=field_eq(settings,"account_policy","1");
    if(!enabled && !marker) goto done;
    plan=json_object_new_object(); put_string(plan,"name",name);
    J *values=json_object_new_object(),*sections=json_object_new_object(); json_object_object_add(plan,"values",values); json_object_object_add(plan,"sections",sections);
    J *reserved=list_without(member(row,"reserved_ip"),field_eq(marker,"home_added","1") ? string_member(marker,"home","") : NULL);
    json_object_object_add(values,"reserved_ip",reserved);
    for(size_t i=0;i<4;i++) {
        char key[40]; snprintf(key,sizeof(key),"before_%s",options[i]); const char *current=string_member(row,options[i],"");
        put_string(values,options[i],marker && !strcmp(current,"1") ? prior_get(marker,key) : current);
    }
    char path[80]; snprintf(path,sizeof(path),"/etc/%s/ucode/hijack.ut",name);
    if(!read(path,FILE_LIMIT,&before,context,error)) goto invalid;
    if(!before.exists || memchr(before.data,0,before.length)) { fail(error,"guard_proxy_template"); goto invalid; }
    base=field_eq(marker,"template_added","1") ? proxy_template(before.data,true,error) : copy_string(before.data);
    if(!base) goto invalid;
    J *file=json_object_new_object(); json_object_object_add(plan,"file",file);
    put_string(file,"path",path); put_string(file,"before",before.data); put_string(file,"after",base);
    if(enabled) {
        const char *tcp=string_member(row,"tcp_mode",""),*udp=string_member(row,"udp_mode","");
        if(str_eq(config_get(config,name,"config","core_only",""),"1") || !row ||
           (strcmp(tcp,"redirect") && strcmp(tcp,"tproxy") && strcmp(tcp,"tun")) || (strcmp(udp,"tproxy") && strcmp(udp,"tun"))) { fail(error,"guard_proxy_mode"); goto invalid; }
        Pool pools[3]; if(!access_validate(settings,"all",pools,error)) goto invalid;
        char *after=proxy_template(base,false,error); if(!after) goto invalid;
        put_string(file,"after",after);
        J *owned=json_object_new_object(); json_object_object_add(plan,"marker",owned); put_string(owned,".type","lansyra_access"); put_string(owned,"before_format","1");
        put_string(owned,"direct",pools[0].cidr); put_string(owned,"proxy",pools[1].cidr); put_string(owned,"home",string_member(settings,"home_network",""));
        put_string(owned,"home_added",list_add(reserved,string_member(settings,"home_network","")) ? "1" : "0");
        put_string(owned,"template_added",strcmp(after,base) ? "1" : "0"); free(after);
        for(size_t i=0;i<4;i++) { char key[40]; snprintf(key,sizeof(key),"before_%s",options[i]); prior_save(owned,key,string_member(values,options[i],"")); put_string(values,options[i],"1"); }
        for(size_t i=0;i<2;i++) json_object_object_add(sections,ids[i],access_section(pools[i].cidr,i!=0));
    }
    goto done;
invalid:
    fail(error,conflict); json_object_put(plan); plan=NULL;
done:
    free(base); file_free(&before); json_object_put(marker); json_object_put(row); return plan;
}
J *proxy_plan(Config *config,J *settings,FileReader read,void *context,Error *error) {
    const char *name=proxy_select(config,settings,error);
    if(!name || error->code) return NULL;
    return !strcmp(name,"openclash") ? openclash_plan(config,settings,error) : ucode_plan(config,settings,name,read ? read : read_file,context,error);
}
J *proxy_restore_plan(Config *config,const ProxyProvider *provider,FileReader read,void *context,Error *error) {
    if(provider==&proxy_providers[0]) return openclash_plan(config,NULL,error);
    if(provider==&proxy_providers[1] || provider==&proxy_providers[2])
        return ucode_plan(config,NULL,provider->name,read ? read : read_file,context,error);
    fail(error,"bad_request"); return NULL;
}
static bool list_matches(J *current,J *expected) { J *value=list_without(current,NULL); bool same=json_object_equal(value,expected); json_object_put(value); return same; }
static bool marker_matches(J *actual,J *expected,bool openclash) {
    if(!actual || !expected || member(actual,"before_format")) return section_equal(actual,expected);
    J *compat=json_clone(actual);
    bool ok=compat!=NULL;
    if(ok) {
        put_string(compat,"before_format","1");
        if(openclash) {
            const char *prior=prior_get(actual,"dns_before");
            if(prior) prior_save(compat,"dns_before",prior); else ok=false;
        } else for(size_t i=0;ok && i<sizeof(options)/sizeof(*options);i++) {
            char key[40]; snprintf(key,sizeof(key),"before_%s",options[i]);
            const char *prior=prior_get(actual,key);
            if(prior) prior_save(compat,key,prior); else ok=false;
        }
    }
    ok=ok && section_equal(compat,expected);
    json_object_put(compat); return ok;
}
bool proxy_matches(Config *config,J *plan) {
    if(!plan) return true;
    const char *name=string_member(plan,"name",""); bool openclash=!strcmp(name,"openclash"),same=true;
    J *marker=config_section(config,name,marker_id),*row=config_section(config,name,openclash ? "config" : "proxy");
    if(!marker_matches(marker,member(plan,"marker"),openclash)) same=false;
    if(openclash) {
        if(!list_matches(member(row,string_member(plan,"key","")),member(plan,"values")) || !list_matches(member(row,"wan_ac_black_ips"),member(plan,"destinations")) ||
           !str_eq(string_member(row,"enable_redirect_dns",""),string_member(plan,"dns",""))) same=false;
    } else {
        J *values=member(plan,"values");
        json_object_object_foreach(values,key,value) {
            if(json_object_is_type(value,json_type_array)) { if(!list_matches(member(row,key),value)) same=false; }
            else if(!str_eq(string_member(row,key,""),string_value(value))) same=false;
        }
        for(size_t i=0;i<2;i++) { J *actual=config_section(config,name,ids[i]); if(!section_equal(actual,member(member(plan,"sections"),ids[i]))) same=false; json_object_put(actual); }
        if(member(plan,"marker")) {
            J *order=config_sections(config,name,"lan_access_control");
            for(size_t i=0;i<2;i++) if(!field_eq(json_object_array_get_idx(order,i),".name",ids[i])) same=false;
            json_object_put(order);
        }
        if(!json_object_equal(member(member(plan,"file"),"before"),member(member(plan,"file"),"after"))) same=false;
    }
    json_object_put(marker); json_object_put(row); return same;
}
static bool option_write(Config *config,const char *name,const char *section,const char *key,J *value,Error *error) {
    return config_set(config,name,section,key,string_value(value) && !*string_value(value) ? NULL : value,error);
}
bool proxy_apply(Config *config,J *plan,Error *error) {
    if(!plan) return true;
    const char *name=string_member(plan,"name","");
    if(!strcmp(name,"openclash")) {
        if(!option_write(config,name,"config",string_member(plan,"key",""),member(plan,"values"),error) ||
           !option_write(config,name,"config","wan_ac_black_ips",member(plan,"destinations"),error) ||
           !option_write(config,name,"config","enable_redirect_dns",member(plan,"dns"),error)) return false;
    } else {
        J *values=member(plan,"values");
        json_object_object_foreach(values,key,value) { if(!option_write(config,name,"proxy",key,value,error)) return false; }
        for(size_t i=0;i<2;i++) if(!config_replace(config,name,ids[i],member(member(plan,"sections"),ids[i]),error)) return false;
        if(member(plan,"marker") && (!config_reorder(config,name,ids[1],0,error) || !config_reorder(config,name,ids[0],0,error))) return false;
    }
    return config_replace(config,name,marker_id,member(plan,"marker"),error);
}
