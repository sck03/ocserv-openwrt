/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "guard_nft.h"
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

typedef struct { uint64_t handle; bool present,owned; } Table;

bool guard_nft_owner_valid(const char *owner) {
    return owner && strlen(owner)==32 && strspn(owner,"0123456789abcdef")==32;
}
static int nft(const RuntimeRunner *runner,const char *const args[],Text *result) {
    CommandOptions options={.timeout_ms=10000,.limit=COMMAND_LIMIT};
    if(runner && runner->execute) return runner->execute(args,options.timeout_ms,result,runner->context);
    return command_run(args,&options,result);
}
static J *list(const RuntimeRunner *runner,bool scoped,Error *error) {
    const char *const tables[]={"/usr/sbin/nft","-j","-a","list","tables",NULL};
    const char *const rules[]={"/usr/sbin/nft","-j","-a","list","table","inet",GUARD_TABLE,NULL};
    Text text={0}; int status=nft(runner,scoped ? rules : tables,&text);
    Error parse={0};
    /* nft's JSON protocol represents verdicts such as drop as null. */
    J *result=!status && text.length<=COMMAND_LIMIT ? parse_json(text.data,text.length,true,&parse) : NULL;
    text_free(&text);
    J *rows=member(result,"nftables");
    if(!array_limit(rows,4096)) { json_object_put(result); fail(error,"guard_firewall_failed"); return NULL; }
    json_object_get(rows); json_object_put(result); return rows;
}
static bool find_table(J *rows,const char *owner,Table *table,Error *error) {
    char comment[sizeof(GUARD_OWNER_PREFIX)+32];
    if(owner) snprintf(comment,sizeof(comment),"%s%s",GUARD_OWNER_PREFIX,owner);
    for(size_t i=0;i<json_object_array_length(rows);i++) {
        J *item=member(json_object_array_get_idx(rows,i),"table");
        if(!field_eq(item,"family","inet") || !field_eq(item,"name",GUARD_TABLE)) continue;
        J *handle=member(item,"handle");
        if(table->present || !json_object_is_type(handle,json_type_int) || json_object_get_int64(handle)<=0)
            return fail(error,"guard_firewall_failed");
        *table=(Table){.handle=json_object_get_uint64(handle),.present=true,.owned=owner && field_eq(item,"comment",comment)};
    }
    return true;
}
static bool observe(const RuntimeRunner *runner,const char *owner,Table *table,Error *error) {
    J *rows=list(runner,false,error);
    bool ok=rows!=NULL;
    for(size_t i=0;ok && i<json_object_array_length(rows);i++) {
        J *row=json_object_array_get_idx(rows,i),*item=member(row,"table");
        ok=(json_object_is_type(row,json_type_object) && json_object_object_length(row)==1 &&
            (json_object_is_type(member(row,"metainfo"),json_type_object) ||
             (string_value(member(item,"name")) && string_value(member(item,"family"))))) || fail(error,"guard_firewall_failed");
    }
    if(ok) ok=find_table(rows,owner,table,error);
    json_object_put(rows); return ok;
}
bool guard_nft_available(const RuntimeRunner *runner,Error *error) {
    Table table={0};
    return observe(runner,NULL,&table,error) && (!table.present || fail(error,"guard_section_conflict"));
}
bool guard_nft_claim(const RuntimeRunner *runner,const char *owner,Error *error) {
    if(!guard_nft_owner_valid(owner)) return fail(error,"guard_state_invalid");
    /* create, not add: a same-name table appearing after preflight makes the
     * kernel reject this command rather than change the existing table. */
    char comment[sizeof(GUARD_OWNER_PREFIX)+34]; snprintf(comment,sizeof(comment),"\"%s%s\"",GUARD_OWNER_PREFIX,owner);
    const char *const args[]={"/usr/sbin/nft","create","table","inet",GUARD_TABLE,"{","comment",comment,";","}",NULL};
    Text output={0}; int status=nft(runner,args,&output); text_free(&output);
    return !status || fail(error,"guard_firewall_failed");
}
bool guard_nft_verify(const RuntimeRunner *runner,const char *owner,Error *error) {
    if(!guard_nft_owner_valid(owner)) return fail(error,"guard_state_invalid");
    J *rows=list(runner,true,error); if(!rows) return false;
    Table table={0}; bool ok=find_table(rows,owner,&table,error) && table.owned;
    unsigned hooks=0;
    for(size_t i=0;ok && i<json_object_array_length(rows);i++) {
        J *chain=member(json_object_array_get_idx(rows,i),"chain");
        if(!field_eq(chain,"family","inet") || !field_eq(chain,"table",GUARD_TABLE)) continue;
        if(field_eq(chain,"name","reject_unauthenticated_transit") && field_eq(chain,"hook","prerouting")) hooks|=1;
        if(field_eq(chain,"name","before_proxy") && field_eq(chain,"hook","prerouting")) hooks|=2;
        if(field_eq(chain,"name","nat_vpn_to_main_router") && field_eq(chain,"hook","postrouting")) hooks|=4;
    }
    json_object_put(rows);
    return (ok && hooks==7) || fail(error,"guard_firewall_failed");
}
bool guard_nft_remove(const RuntimeRunner *runner,const char *owner,Error *error) {
    if(owner && !guard_nft_owner_valid(owner)) return fail(error,"guard_state_invalid");
    Table table={0}; if(!observe(runner,owner,&table,error)) return false;
    if(!table.present) return true;
    if(!table.owned) return fail(error,"guard_section_conflict");
    /* Select by the observed kernel handle, not by a reusable table name. */
    char handle[24]; snprintf(handle,sizeof(handle),"%" PRIu64,table.handle);
    const char *const args[]={"/usr/sbin/nft","delete","table","inet","handle",handle,NULL};
    Text output={0}; int status=nft(runner,args,&output); text_free(&output);
    if(status) return fail(error,"guard_firewall_failed");
    table=(Table){0};
    return observe(runner,owner,&table,error) && (!table.present || fail(error,"guard_section_conflict"));
}
