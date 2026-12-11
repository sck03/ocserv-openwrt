/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "bus.h"
#include <libubus.h>
#include <libubox/blobmsg_json.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define BUS_LIMIT ((size_t)1048576)
typedef struct { const char *socket,*object,*method; J *input,*result; unsigned timeout; bool failed; } Call;
static void reply(struct ubus_request *request,int type,struct blob_attr *message) {
    (void)type; Call *call=request->priv;
    /* Our query contracts have one reply object. Reject ambiguous multi-replies. */
    if(call->result || !message || blob_raw_len(message)>BUS_LIMIT) { call->failed=true; return; }
    char *json=blobmsg_format_json(message,true); Error error={0};
    if(!json || strlen(json)>BUS_LIMIT) call->failed=true;
    else call->result=parse_json(json,strlen(json),true,&error);
    if(!json_object_is_type(call->result,json_type_object)) call->failed=true;
    free(json);
}
static int invoke(void *context) {
    Call *call=context; struct blob_buf buffer={0};
    struct ubus_context *bus=ubus_connect(call->socket);
    if(!bus) return 1;
    uint32_t id=0; int status=ubus_lookup_id(bus,call->object,&id);
    if(!status) {
        blob_buf_init(&buffer,0);
        if(!blobmsg_add_json_from_string(&buffer,json_object_to_json_string_ext(call->input,JSON_C_TO_STRING_PLAIN))) status=1;
        else status=ubus_invoke(bus,id,call->method,buffer.head,reply,call,(int)call->timeout);
    }
    blob_buf_free(&buffer); ubus_free(bus);
    if(!status && !call->failed) {
        if(!call->result) call->result=json_object_new_object();
        const char *data=json_object_to_json_string_ext(call->result,JSON_C_TO_STRING_PLAIN); size_t length=strlen(data);
        while(length) {
            ssize_t written=write(STDOUT_FILENO,data,length);
            if(written<0 && errno==EINTR) continue;
            if(written<=0) { status=1; break; }
            data+=written; length-=(size_t)written;
        }
    } else status=1;
    json_object_put(call->result); return status ? 1 : 0;
}
J *bus_call_socket(const char *socket,const char *object,const char *method,J *input,unsigned timeout,Error *error) {
    if(!plain_text(object,128) || !*object || !plain_text(method,64) || !*method ||
       !timeout || timeout>90000 || (input && !json_object_is_type(input,json_type_object))) { fail(error,"bad_request"); return NULL; }
    J *arguments=input ? json_object_get(input) : json_object_new_object();
    if(strlen(json_object_to_json_string_ext(arguments,JSON_C_TO_STRING_PLAIN))>FILE_LIMIT) {
        json_object_put(arguments); fail(error,"bad_request"); return NULL;
    }
    Call call={.socket=socket,.object=object,.method=method,.input=arguments,.timeout=timeout};
    CommandOptions options={.timeout_ms=timeout,.limit=BUS_LIMIT}; Text output={0};
    int status=process_worker(invoke,&call,&options,&output); json_object_put(arguments);
    J *result=status==0 ? parse_json(output.data,output.length,true,error) : NULL; text_free(&output);
    if(!json_object_is_type(result,json_type_object)) { json_object_put(result); fail(error,"bus_unavailable"); return NULL; }
    return result;
}
J *bus_call(const char *object,const char *method,J *input,unsigned timeout,Error *error) {
    return bus_call_socket(NULL,object,method,input,timeout,error);
}
