/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "rpc_local.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static J *read_call(int fd,Error *error) {
    struct stat st;
    if(fd<3 || fstat(fd,&st) || !S_ISREG(st.st_mode) || st.st_uid!=geteuid() || st.st_nlink!=0 ||
       (st.st_mode&(S_IRWXG|S_IRWXO)) || st.st_size<=0 || (uint64_t)st.st_size>RPC_MESSAGE_LIMIT) {
        fail(error,"bad_request"); return NULL;
    }
    size_t size=(size_t)st.st_size,used=0;
    char *text=allocate(size+1,1); J *out=NULL;
    while(used<size) {
        ssize_t n=pread(fd,text+used,size-used,(off_t)used);
        if(n<0 && errno==EINTR) continue;
        if(n<=0) { fail(error,"bad_request"); break; }
        used+=(size_t)n;
    }
    if(used==size) out=parse_json(text,size,false,error);
    free(text); return out;
}
bool rpc_local(int fd,const RpcBackend *backend,Error *error) {
    Error request_error={0}; J *call=read_call(fd,&request_error),*result=NULL;
    /* Descendant commands must never inherit the descriptor with request data. */
    if(fd>=3) close(fd);
    if(json_object_is_type(call,json_type_object)) {
        J *context=member(call,"identity");
        RpcIdentity identity={.session=string_value(member(context,"session")), .peer=string_value(member(context,"peer")),
            .read=flag(context,"read"), .permissions={.write=flag(context,"write"), .settings=flag(context,"settings"), .guard=flag(context,"guard")}};
        result=rpc_dispatch(backend,&identity,string_value(member(call,"method")),member(call,"params"),string_value(member(call,"payload")),&request_error);
    } else fail(&request_error,"bad_request");
    json_object_put(call);
    J *out=rpc_reply(result,&request_error);
    const char *text=json_object_to_json_string_ext(out,JSON_C_TO_STRING_PLAIN);
    bool ok=text && strlen(text)<=RPC_REPLY_LIMIT && puts(text)>=0 && !fflush(stdout);
    json_object_put(out);
    return ok || fail(error,"reply_failed");
}
