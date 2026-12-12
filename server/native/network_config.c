/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "network_config.h"
#include "paths.h"
#include <stdlib.h>
#include <string.h>

static bool offload_value(const char *value) { return str_eq(value,"absent") || str_eq(value,"0") || str_eq(value,"1"); }
static void write_option(J *plan,const char *id,const char *key,const char *value) {
    J *entry=json_object_new_object(); put_string(entry,"id",id); put_string(entry,"key",key); put_string(entry,"value",value);
    json_object_array_add(member(plan,"writes"),entry);
}
J *offloading_plan(Config *config,bool enabled,Error *error) {
    J *records=config_sections(config,"ocserv","ocserv_offloading"), *defaults=config_sections(config,"firewall","defaults");
    J *indexed=json_object_new_object(), *current=json_object_new_object();
    J *plan=json_tokener_parse("{\"writes\":[],\"add\":[],\"remove\":[],\"preserved\":0,\"impact\":\"none\",\"owned\":0}");
    const char *keys[]={"flow_offloading","flow_offloading_hw"}, *fields[]={"software","hardware"};
    unsigned preserved=0;
    for(size_t i=0;i<json_object_array_length(records);i++) {
        J *row=json_object_array_get_idx(records,i); const char *source=string_value(member(row,"source"));
        if(!field_eq(row,"version","1") || !source || !*source || strlen(source)>128 || member(indexed,source) ||
           !offload_value(string_value(member(row,"software"))) || !offload_value(string_value(member(row,"hardware")))) goto invalid;
        for(const char *p=source;*p;p++) if(!((*p>='a'&&*p<='z')||(*p>='A'&&*p<='Z')||(*p>='0'&&*p<='9')||*p=='_')) goto invalid;
        json_object_object_add(indexed,source,json_object_get(row));
    }
    put_int(plan,"owned",(int64_t)json_object_array_length(records));
    for(size_t i=0;i<json_object_array_length(defaults);i++) {
        J *row=json_object_array_get_idx(defaults,i); const char *id=string_member(row,".name",""); json_object_object_add(current,id,json_object_get(row));
        if(!enabled) continue;
        if(!member(indexed,id)) {
            J *added=json_object_new_object(); put_string(added,"source",id); put_string(added,"version","1");
            for(size_t j=0;j<2;j++) {
                const char *value=string_member(row,keys[j],"absent");
                if(!offload_value(value) || (member(row,keys[j]) && !string_value(member(row,keys[j])))) { json_object_put(added); goto invalid; }
                put_string(added,fields[j],value);
            }
            json_object_array_add(member(plan,"add"),added);
        }
        for(size_t j=0;j<2;j++) if(!field_eq(row,keys[j],"0")) write_option(plan,id,keys[j],"0");
    }
    if(!enabled) for(size_t i=0;i<json_object_array_length(records);i++) {
        J *record=json_object_array_get_idx(records,i); const char *source=string_member(record,"source",""); J *row=member(current,source);
        if(row) for(size_t j=0;j<2;j++) {
            const char *before=string_member(record,fields[j],"absent");
            if(!str_eq(string_member(row,keys[j],"absent"),before)) {
                if(field_eq(row,keys[j],"0")) write_option(plan,source,keys[j],before); else preserved++;
            }
        }
        json_object_array_add(member(plan,"remove"),json_object_new_string(string_member(record,".name","")));
    }
    put_int(plan,"preserved",preserved);
    if(json_object_array_length(member(plan,"writes"))) put_string(plan,"impact",enabled ? "disable" : "restore");
    put_bool(plan,"changed",json_object_array_length(member(plan,"writes")) || json_object_array_length(member(plan,"add")) || json_object_array_length(member(plan,"remove")));
    json_object_put(records); json_object_put(defaults); json_object_put(indexed); json_object_put(current); return plan;
invalid:
    json_object_put(records); json_object_put(defaults); json_object_put(indexed); json_object_put(current); json_object_put(plan); fail(error,"offloading_state_invalid"); return NULL;
}
J *offloading_status(Config *config,bool enabled) {
    Error error={0}; J *plan=offloading_plan(config,false,&error), *status=json_object_new_object();
    put_bool(status,"valid",plan!=NULL); put_bool(status,"enabled",enabled);
    if(plan) { put_int(status,"owned",json_object_get_int64(member(plan,"owned"))); put_int(status,"external_changes",json_object_get_int64(member(plan,"preserved"))); }
    json_object_put(plan); return status;
}
bool offloading_apply(Config *config,J *plan,Error *error) {
    J *rows=member(plan,"add");
    for(size_t i=0;i<json_object_array_length(rows);i++) {
        char *id=NULL; if(!config_add(config,"ocserv","ocserv_offloading",&id,error)) return false;
        J *row=json_object_array_get_idx(rows,i); bool ok=true;
        json_object_object_foreach(row,key,value) { if(ok) ok=config_set(config,"ocserv",id,key,value,error); }
        free(id); if(!ok) return false;
    }
    rows=member(plan,"writes");
    for(size_t i=0;i<json_object_array_length(rows);i++) {
        J *row=json_object_array_get_idx(rows,i); const char *value=string_member(row,"value","");
        if(!config_string(config,"firewall",string_member(row,"id",""),string_member(row,"key",""),!strcmp(value,"absent") ? NULL : value,error)) return false;
    }
    rows=member(plan,"remove");
    for(size_t i=0;i<json_object_array_length(rows);i++) if(!config_delete(config,"ocserv",string_value(json_object_array_get_idx(rows,i)),NULL,error)) return false;
    return true;
}
bool section_equal(J *actual,J *expected) {
    if(!actual || !expected) return actual==expected;
    json_object_object_foreach(expected,key,value) { if(!json_object_equal(member(actual,key),value)) return false; }
    json_object_object_foreach(actual,actual_key,actual_value) { (void)actual_value; if(actual_key[0]!='.' && !member(expected,actual_key)) return false; }
    return true;
}
static bool compatible(J *actual,J *expected) {
    return !actual || (json_object_equal(member(actual,".type"),member(expected,".type")) &&
        (!member(actual,"name") || !member(expected,"name") || json_object_equal(member(actual,"name"),member(expected,"name"))));
}
bool firewall_matches(Config *config,J *settings,Error *error) {
    J *sections=firewall_sections(settings,error); if(!sections) return false;
    bool matches=true;
    json_object_object_foreach(sections,id,expected) { J *actual=config_section(config,"firewall",id); if(!section_equal(actual,expected)) matches=false; json_object_put(actual); }
    if(!field_eq(settings,"udp","1") && config_get(config,"firewall","ocserv_vpn_entry_udp",NULL,NULL)) matches=false;
    if(!field_eq(settings,"account_policy","1") && config_get(config,"firewall","ocserv_account_policy",NULL,NULL)) matches=false;
    J *plan=offloading_plan(config,field_eq(settings,"account_policy","1"),error); if(!plan || flag(plan,"changed")) matches=false;
    json_object_put(plan); json_object_put(sections); return matches;
}
bool firewall_apply(Config *config,J *settings,bool *records_changed,Error *error) {
    J *sections=firewall_sections(settings,error); if(!sections) return false;
    bool ok=true;
    json_object_object_foreach(sections,id,expected) { J *actual=config_section(config,"firewall",id); if(!compatible(actual,expected)) ok=fail(error,"firewall_section_conflict"); json_object_put(actual); }
    const char *optional[]={"ocserv_vpn_entry_udp","ocserv_account_policy"};
    for(size_t i=0;ok && i<2;i++) if(!member(sections,optional[i])) {
        J *actual=config_section(config,"firewall",optional[i]);
        if(actual) {
            bool owned=i ? field_eq(actual,".type","include") && field_eq(actual,"path",ACCESS_RULES_FILE) :
                field_eq(actual,".type","rule") && field_eq(actual,"name","Allow ocserv UDP from LAN");
            ok=owned ? config_delete(config,"firewall",optional[i],NULL,error) : fail(error,"firewall_section_conflict");
        }
        json_object_put(actual);
    }
    J *plan=ok ? offloading_plan(config,field_eq(settings,"account_policy","1"),error) : NULL;
    if(ok) ok=plan && offloading_apply(config,plan,error);
    json_object_object_foreach(sections,write_id,write_value) { if(ok) ok=config_replace(config,"firewall",write_id,write_value,error); }
    if(records_changed) *records_changed=ok &&
        (json_object_array_length(member(plan,"add")) || json_object_array_length(member(plan,"remove")));
    json_object_put(plan); json_object_put(sections); return ok;
}
