/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "rpc_local.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define CHECK(expr) do { if(!(expr)) { fprintf(stderr,"%d: %s\n",__LINE__,#expr); exit(1); } } while(0)
static const char session[]="0123456789abcdef0123456789abcdef";
static const char peer[]="192.0.2.20";
static unsigned calls;
static J *kind(const char *method) { J *out=json_object_new_object(); put_string(out,"method",method); return out; }
static J *query(const char *method,J *request,const BackendPermissions *permissions,const char *trusted_peer,Error *error) {
    (void)request; (void)error; calls++;
    if(str_eq(method,"download")) {
        J *file=json_object_new_object(); put_string(file,"filename","Lansyra.vpn"); put_string(file,"content","fixture profile\n"); return file;
    }
    J *out=kind(method); put_bool(out,"write",permissions->write); put_bool(out,"settings",permissions->settings);
    put_bool(out,"guard",permissions->guard); if(trusted_peer) put_string(out,"peer",trusted_peer);
    return out;
}
static J *action(J *request,const char *trusted_peer,Error *error) {
    (void)error; calls++;
    if(field_eq(request,"action","guard")) CHECK(str_eq(trusted_peer,peer));
    else CHECK(!trusted_peer);
    return kind("action");
}
static J *submit(J *request,const char *owner,Error *error) {
    (void)request; (void)error; calls++; CHECK(str_eq(owner,session)); return kind("submitted");
}
static J *operation(const char *id,const char *owner,Error *error) {
    (void)error; calls++; CHECK(str_eq(owner,session) && str_eq(id,"operation-id")); return kind("operation");
}
static const RpcBackend backend={.query=query,.action=action,.submit=submit,.operation=operation};

static void rejected(RpcIdentity *identity,const char *method,const char *payload,const char *code) {
    unsigned previous=calls; Error error={0};
    CHECK(!rpc_dispatch(&backend,identity,method,NULL,payload,&error) && str_eq(error.code,code) && calls==previous);
}
static void dispatch(void) {
    const char save[]="{\"api_version\":10,\"action\":\"save_user\",\"write\":true}";
    const char settings[]="{\"api_version\":10,\"action\":\"settings_plan\"}";
    const char guard[]="{\"api_version\":10,\"action\":\"guard\",\"peer\":\"192.0.2.99\",\"command\":\"confirm\"}";
    rejected(NULL,"data",NULL,"forbidden");
    RpcIdentity who={.session=session,.peer=peer,.permissions={.write=true,.settings=true,.guard=true}};
    rejected(&who,"data",NULL,"forbidden");
    who.read=true; who.session="00000000000000000000000000000000";
    rejected(&who,"data",NULL,"forbidden"); who.session=session;
    who.permissions.write=false;
    Error error={0}; J *out=rpc_dispatch(&backend,&who,"data",NULL,NULL,&error);
    CHECK(field_eq(out,"method","data") && !flag(out,"write") && !flag(out,"settings") && !flag(out,"guard") && !member(out,"peer"));
    json_object_put(out);
    rejected(&who,"action",save,"forbidden"); rejected(&who,"operation",NULL,"forbidden");
    who.permissions.write=true; who.permissions.settings=false;
    rejected(&who,"action",settings,"forbidden"); rejected(&who,"action",guard,"forbidden");
    who.permissions.settings=true; who.peer="::ffff:192.0.2.20";
    rejected(&who,"action",guard,"guard_admin_not_lan"); who.peer=peer;
    rejected(&who,"action","{\"api_version\":9,\"action\":\"guard\"}","interface_mismatch");
    rejected(&who,"action","{\"api_version\":10,\"action\":\"guard\",\"background\":true}","bad_action");
    rejected(&who,"action","{\"api_version\":10,\"action\":\"service\",\"background\":\"yes\"}","bad_request");
    rejected(&who,"action","{\"api_version\":10,\"action\":\"guard\",\"action\":\"save_user\"}","bad_request");
    rejected(&who,"arbitrary",NULL,"bad_request");
    char *large=allocate(RPC_PAYLOAD_LIMIT+2,1); memset(large,' ',RPC_PAYLOAD_LIMIT+1);
    rejected(&who,"action",large,"bad_request"); free(large);
    J *forged=json_object_new_object(); put_string(forged,"payload",guard);
    out=rpc_dispatch(&backend,&who,"action",forged,NULL,&error); json_object_put(forged);
    CHECK(!out && str_eq(error.code,"bad_request")); error=(Error){0};
    out=rpc_dispatch(&backend,&who,"action",NULL,guard,&error); CHECK(field_eq(out,"method","action")); json_object_put(out);
    out=rpc_dispatch(&backend,&who,"action",NULL,save,&error); CHECK(field_eq(out,"method","action")); json_object_put(out);
    out=rpc_dispatch(&backend,&who,"action",NULL,"{\"api_version\":10,\"action\":\"service\",\"background\":true,\"session\":\"foreign\"}",&error);
    CHECK(field_eq(out,"method","submitted")); json_object_put(out);
    J *params=json_object_new_object(); put_string(params,"id","operation-id"); put_string(params,"session","foreign");
    out=rpc_dispatch(&backend,&who,"operation",params,NULL,&error); CHECK(field_eq(out,"method","operation"));
    json_object_put(out); json_object_put(params);
}
static void local(bool anonymous) {
    char name[]="/tmp/lansyra-rpc-test-XXXXXX"; int fd=mkstemp(name); CHECK(fd>=3);
    if(anonymous) CHECK(!unlink(name));
    char request[512]; int size=snprintf(request,sizeof(request),
        "{\"method\":\"data\",\"identity\":{\"session\":\"%s\",\"read\":true},\"params\":{\"peer\":\"192.0.2.88\"}}",session);
    CHECK(size>0 && (size_t)size<sizeof(request) && write(fd,request,(size_t)size)==size);
    int pipefd[2],saved=dup(STDOUT_FILENO); CHECK(saved>=0 && !pipe(pipefd) && dup2(pipefd[1],STDOUT_FILENO)>=0);
    CHECK(!close(pipefd[1]));
    Error error={0}; unsigned previous=calls; CHECK(rpc_local(fd,&backend,&error));
    CHECK(dup2(saved,STDOUT_FILENO)>=0 && !close(saved));
    Text got={0}; char chunk[128]; ssize_t length;
    while((length=read(pipefd[0],chunk,sizeof(chunk)-1))>0) { chunk[length]=0; text_add(&got,chunk); }
    CHECK(length==0 && !close(pipefd[0]));
    J *result=parse_json(got.data,got.length,false,&error); CHECK(result && !error.code);
    if(anonymous) CHECK(flag(result,"ok") && field_eq(member(result,"data"),"method","data") && !member(member(result,"data"),"peer") && calls==previous+1);
    else { CHECK(!flag(result,"ok") && field_eq(result,"error","bad_request") && calls==previous); CHECK(!unlink(name)); }
    json_object_put(result); text_free(&got);
}
int main(int argc,char **argv) {
    if(argc==3 && str_eq(argv[1],"--bridge-fixture")) {
        uint64_t fd; Error error={0};
        CHECK(decimal(argv[2],65535,&fd) && rpc_local((int)fd,&backend,&error));
        return 0;
    }
    CHECK(argc==1); dispatch(); local(true); local(false); return 0;
}
