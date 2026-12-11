/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "route_policy.h"
#include <stdlib.h>
#include <string.h>

bool device_valid(const char *device) {
    if(!device || !*device || strlen(device)>15) return false;
    for(const char *p=device;*p;p++) if(!((*p>='a'&&*p<='z')||(*p>='A'&&*p<='Z')||(*p>='0'&&*p<='9')||*p=='_'||*p=='.'||*p=='-')) return false;
    return true;
}
static bool number(J *value,uint64_t maximum,uint64_t *out) {
    if(json_object_is_type(value,json_type_int) && json_object_get_int64(value)>=0) {
        uint64_t result=json_object_get_uint64(value); if(result>maximum) return false; *out=result; return true;
    }
    const char *text=string_value(value);
    if(text && !strncmp(text,"0x",2)) {
        uint64_t result=0; text+=2; if(!*text) return false;
        while(*text) {
            unsigned digit; char c=*text++;
            if(c>='0'&&c<='9') digit=(unsigned)(c-'0'); else if(c>='a'&&c<='f') digit=(unsigned)(c-'a'+10); else if(c>='A'&&c<='F') digit=(unsigned)(c-'A'+10); else return false;
            if(result>maximum/16 || (result==maximum/16 && digit>maximum%16)) return false;
            result=result*16+digit;
        }
        *out=result; return true;
    }
    return decimal(text,maximum,out);
}
static bool integer_field(J *row,const char *key,uint64_t expected) {
    uint64_t value; return number(member(row,key),UINT32_MAX,&value) && value==expected;
}
static bool canonical_pool(const char *value) {
    if(!value || strlen(value)>19) return false;
    char copy[20]; strcpy(copy,value); char *separator=strchr(copy,'/'); if(!separator) return false; *separator++=0;
    Pool pool; Error error={0}; return pool4(copy,separator,&pool,&error) && !strcmp(pool.cidr,value);
}
static J *rule(unsigned priority,const char *source,const char *destination,unsigned table) {
    J *row=json_object_new_object(); put_int(row,"priority",priority); put_string(row,"src",source); if(destination) put_string(row,"dst",destination); put_int(row,"table",table); return row;
}
static void route_set(J *routes,J *spec,unsigned table,const char *gateway) {
    J *lan=json_object_new_object(); put_string(lan,"dst",string_member(spec,"home","")); put_string(lan,"dev",string_member(spec,"device","")); put_string(lan,"prefsrc",string_member(spec,"address",""));
    J *unreachable=json_object_new_object(); put_string(unreachable,"type","unreachable"); put_string(unreachable,"dst","default"); put_int(unreachable,"metric",42760);
    J *next=json_object_new_object(); put_string(next,"dst","default"); put_string(next,"gateway",gateway); put_string(next,"dev",string_member(spec,"device","")); put_int(next,"metric",10);
    if(table!=177) { put_int(lan,"table",table); put_int(unreachable,"table",table); put_int(next,"table",table); }
    json_object_array_add(routes,lan); json_object_array_add(routes,unreachable); json_object_array_add(routes,next);
}
J *route_entries(J *spec,Error *error) {
    if(!json_object_is_type(spec,json_type_object) || !json_object_is_type(member(spec,"version"),json_type_int) || json_object_get_int64(member(spec,"version"))!=2 ||
       !canonical_pool(string_value(member(spec,"direct"))) || !canonical_pool(string_value(member(spec,"proxy"))) || !canonical_pool(string_value(member(spec,"home"))) ||
       !ipv4(string_value(member(spec,"gateway")),NULL) || !ipv4(string_value(member(spec,"address")),NULL) || !device_valid(string_value(member(spec,"device"))) ||
       (member(spec,"proxy_gateway") && !ipv4(string_value(member(spec,"proxy_gateway")),NULL))) { fail(error,"access_state_invalid"); return NULL; }
    J *result=json_object_new_object(),*rules=json_object_new_array(),*routes=json_object_new_array();
    json_object_object_add(result,"rules",rules); json_object_object_add(result,"routes",routes);
    const char *direct=string_member(spec,"direct",""),*proxy=string_member(spec,"proxy",""),*home=string_member(spec,"home","");
    json_object_array_add(rules,rule(1100,direct,home,177)); json_object_array_add(rules,rule(1100,proxy,home,177)); json_object_array_add(rules,rule(1101,direct,NULL,177));
    route_set(routes,spec,177,string_member(spec,"gateway",""));
    if(member(spec,"proxy_gateway")) { json_object_array_add(rules,rule(1102,proxy,NULL,187)); route_set(routes,spec,187,string_member(spec,"proxy_gateway","")); }
    return result;
}
J *route_spec(J *settings,const char *device,const char *address,Error *error) {
    Pool pools[3]; if(!access_validate(settings,"all",pools,error)) return NULL;
    if(!device_valid(device) || !ipv4(address,NULL)) { fail(error,"access_topology_changed"); return NULL; }
    J *spec=json_object_new_object(); put_int(spec,"version",2); put_string(spec,"direct",pools[0].cidr); put_string(spec,"proxy",pools[1].cidr); put_string(spec,"home",pools[2].cidr);
    put_string(spec,"gateway",string_member(settings,"direct_gateway","")); put_string(spec,"device",device); put_string(spec,"address",address);
    if(field_eq(settings,"proxy_mode","gateway")) put_string(spec,"proxy_gateway",string_member(settings,"proxy_gateway",""));
    return spec;
}
static const char *scalar(J *row,const char *key,const char *fallback) {
    J *value=member(row,key); if(json_object_is_type(value,json_type_string) || json_object_is_type(value,json_type_int)) return json_object_get_string(value); return fallback;
}
static void add_prefix(Text *key,J *row,const char *address,const char *bits) {
    text_add(key,scalar(row,address,"all")); if(member(row,address) && member(row,bits)) text_format(key,"/%s",scalar(row,bits,""));
}
static const char *route_type(J *row) {
    /* ip -N keeps table IDs unambiguous, but also prints numeric rtnetlink
     * route types. Normalize only the two types we actually own. */
    const char *kind=member(row,"type") ? scalar(row,"type","") : "unicast";
    if(!strcmp(kind,"1")) return "unicast";     /* RTN_UNICAST */
    if(!strcmp(kind,"7")) return "unreachable"; /* RTN_UNREACHABLE */
    return kind;
}
char *route_key(J *row,bool rule_entry) {
    Text key={0};
    if(rule_entry) {
        text_format(&key,"%s|",scalar(row,"priority","")); add_prefix(&key,row,"src","srclen"); text_add(&key,"|"); add_prefix(&key,row,"dst","dstlen"); text_format(&key,"|%s",scalar(row,"table",""));
    } else text_format(&key,"%s|%s|%s|%s|%s|%s|%s",route_type(row),scalar(row,"dst",""),scalar(row,"gateway",""),scalar(row,"dev",""),scalar(row,"prefsrc",""),scalar(row,"metric","0"),scalar(row,"table","177"));
    return text_take(&key);
}
static bool fields_allowed(J *row,const char *const *allowed,size_t count) {
    if(!json_object_is_type(row,json_type_object)) return false;
    json_object_object_foreach(row,key,value) {
        (void)value; bool known=false; for(size_t i=0;i<count;i++) if(!strcmp(key,allowed[i])) { known=true; break; } if(!known) return false;
    }
    return true;
}
bool routes_preemptions(J *rows,Error *error) {
    static const char *const fields[]={"priority","src","srclen","dst","dstlen","table","protocol","fwmark","fwmask"};
    if(!array_limit(rows,8192)) return fail(error,"access_route_conflict");
    for(size_t i=0;i<json_object_array_length(rows);i++) {
        J *row=json_object_array_get_idx(rows,i); uint64_t priority;
        if(!number(member(row,"priority"),UINT32_MAX,&priority)) return fail(error,"access_route_conflict");
        if(priority>=1100) continue;
        bool local=priority==0 && (field_eq(row,"table","local") || integer_field(row,"table",255)) && field_eq(row,"src","all") && !member(row,"dst");
        uint64_t mark=0,mask=UINT32_MAX;
        bool nonzero=number(member(row,"fwmark"),UINT32_MAX,&mark) && (!member(row,"fwmask") || number(member(row,"fwmask"),UINT32_MAX,&mask)) && (mark&mask)!=0;
        if((!local && !nonzero) || (local && member(row,"fwmark")) || !fields_allowed(row,fields,sizeof(fields)/sizeof(fields[0]))) return fail(error,"access_route_conflict");
    }
    return true;
}
J *routes_owned(J *spec,J *rules,J *routes,Error *error) {
    static const char *const rule_fields[]={"priority","src","srclen","dst","dstlen","table","protocol"};
    static const char *const route_fields[]={"type","dst","gateway","dev","prefsrc","metric","protocol","scope","flags","table"};
    if(!array_limit(rules,8192) || !array_limit(routes,8192)) { fail(error,"access_route_conflict"); return NULL; }
    J *entries=spec ? route_entries(spec,error) : json_tokener_parse("{\"rules\":[],\"routes\":[]}"); if(!entries) return NULL;
    J *found=json_tokener_parse("{\"rule\":{},\"route\":{}}"); bool valid=true;
    for(size_t kind=0;valid && kind<2;kind++) {
        J *expected=json_object_new_object(),*items=member(entries,kind ? "routes" : "rules"),*actual=kind ? routes : rules,*seen=member(found,kind ? "route" : "rule");
        for(size_t i=0;i<json_object_array_length(items);i++) { char *key=route_key(json_object_array_get_idx(items,i),kind==0); put_bool(expected,key,true); free(key); }
        for(size_t i=0;valid && i<json_object_array_length(actual);i++) {
            J *row=json_object_array_get_idx(actual,i);
            bool reserved=kind || integer_field(row,"priority",1100) || integer_field(row,"priority",1101) || integer_field(row,"priority",1102) || integer_field(row,"table",177) || integer_field(row,"table",187);
            if(!reserved) continue;
            char *key=route_key(row,kind==0);
            valid=member(expected,key) && !member(seen,key) && fields_allowed(row,kind ? route_fields : rule_fields,kind ? sizeof(route_fields)/sizeof(route_fields[0]) : sizeof(rule_fields)/sizeof(rule_fields[0])) &&
                (!member(row,"table") || integer_field(row,"table",177) || integer_field(row,"table",187)) && (!member(row,"flags") || (array_limit(member(row,"flags"),0)));
            if(valid) put_bool(seen,key,true);
            free(key);
        }
        json_object_put(expected);
    }
    json_object_put(entries);
    if(!valid) { json_object_put(found); found=NULL; fail(error,"access_route_conflict"); } return found;
}
