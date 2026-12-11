/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "rpc_dispatch.h"
#include <string.h>

bool rpc_session_id(const char *value) {
    return value && strlen(value)==32 && strspn(value,"0123456789abcdef")==32 && strspn(value,"0")!=32;
}
static J *action(const RpcBackend *backend,const RpcIdentity *identity,const char *peer,const char *json,Error *error) {
    if(!identity->permissions.write) { fail(error,"forbidden"); return NULL; }
    size_t length=json ? strlen(json) : 0;
    if(!length || length>RPC_PAYLOAD_LIMIT) { fail(error,"bad_request"); return NULL; }
    J *request=parse_json(json,length,false,error),*out=NULL;
    J *version=member(request,"api_version");
    if(!json_object_is_type(request,json_type_object)) fail(error,"bad_request");
    else if(!json_object_is_type(version,json_type_int) || json_object_get_int64(version)!=API_VERSION) fail(error,"interface_mismatch");
    else {
        const char *name=string_value(member(request,"action"));
        bool settings=str_eq(name,"settings") || str_eq(name,"settings_plan"),guard=str_eq(name,"guard");
        J *background=member(request,"background");
        if((settings && !identity->permissions.settings) || (guard && !identity->permissions.guard)) fail(error,"forbidden");
        else if(background && !json_object_is_type(background,json_type_boolean)) fail(error,"bad_request");
        else if(flag(request,"background")) {
            if(str_eq(name,"settings") || str_eq(name,"initcerts") || str_eq(name,"service"))
                out=backend->submit(request,identity->session,error);
            else fail(error,"bad_action");
        } else if(guard && !peer) fail(error,"guard_admin_not_lan");
        else out=backend->action(request,guard ? peer : NULL,error);
    }
    json_object_put(request); return out;
}
J *rpc_dispatch(const RpcBackend *backend,const RpcIdentity *identity,const char *method,J *params,const char *raw,Error *error) {
    if(!identity || !identity->read || !rpc_session_id(identity->session)) { fail(error,"forbidden"); return NULL; }
    RpcIdentity clean=*identity;
    clean.permissions.settings=clean.permissions.write && clean.permissions.settings;
    clean.permissions.guard=clean.permissions.settings && clean.permissions.guard;
    const char *peer=clean.permissions.guard && ipv4(clean.peer,NULL) ? clean.peer : NULL;
    if(str_eq(method,"action")) return action(backend,&clean,peer,raw,error);
    if(str_eq(method,"operation")) {
        if(!clean.permissions.write) { fail(error,"forbidden"); return NULL; }
        return backend->operation(string_value(member(params,"id")),clean.session,error);
    }
    const char *const query[]={"data","status","online","client-status","guard-status","guard-log","proxy-status","download"};
    for(size_t i=0;i<sizeof(query)/sizeof(query[0]);i++) if(str_eq(method,query[i]))
        return backend->query(query[i],params,&clean.permissions,peer,error);
    fail(error,"bad_request"); return NULL;
}
J *rpc_reply(J *result,const Error *error) {
    J *out=json_object_new_object(); put_bool(out,"ok",result!=NULL);
    if(result) json_object_object_add(out,"data",result);
    else put_string(out,"error",error && error->code ? error->code : "internal_error");
    return out;
}
