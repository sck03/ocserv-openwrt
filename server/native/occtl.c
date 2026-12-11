/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "occtl.h"
#include <strings.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

bool rows_write(const char *data,size_t length,void *context) {
    RowStream *stream=context;
    if(stream->failed) return false;
    for(size_t i=0;i<length;i++) {
        char ch=data[i];
        if(stream->state==ARRAY_ROW) {
            if(stream->row.length>=65536) goto failed;
            char byte[2]={ch,0};
            if(!ch) goto failed;
            text_add(&stream->row,byte);
            if(stream->escaped) stream->escaped=false;
            else if(ch=='"') stream->quoted=!stream->quoted;
            else if(stream->quoted) { if(ch=='\\') stream->escaped=true; }
            else if(ch=='{' || ch=='[') { if(++stream->depth>32) goto failed; }
            else if(ch=='}' || ch==']') {
                if(!stream->depth || --stream->depth==0) {
                    if(ch!='}') goto failed;
                    /* occtl 1.6.1 prints both Routes: [] and Routes: "defaultroute".
                     * Neither list projection nor revocation consumes route details. */
                    Error error={0}; J *row=parse_json_omitting_member(stream->row.data,stream->row.length,"Routes",&error);
                    bool ok=row && !error.code && stream->consume(row,stream->context); json_object_put(row);
                    if(!ok) goto failed;
                    stream->row.length=0; if(stream->row.data) stream->row.data[0]=0; stream->state=ARRAY_COMMA;
                }
            }
        } else {
            if(ch && strchr(" \t\r\n",ch)) continue;
            if(stream->state==ARRAY_START && ch=='[') stream->state=ARRAY_FIRST;
            else if((stream->state==ARRAY_FIRST || stream->state==ARRAY_COMMA) && ch==']') stream->state=ARRAY_DONE;
            else if(stream->state==ARRAY_COMMA && ch==',') stream->state=ARRAY_NEXT;
            else if((stream->state==ARRAY_FIRST || stream->state==ARRAY_NEXT) && ch=='{') {
                if(++stream->count>stream->limit) goto failed;
                stream->state=ARRAY_ROW; stream->depth=1; text_add(&stream->row,"{");
            } else goto failed;
        }
    }
    return true;
failed:
    stream->failed=true; return false;
}
bool rows_finish(RowStream *stream) { return !stream->failed && stream->state==ARRAY_DONE; }
void rows_free(RowStream *stream) { text_free(&stream->row); }
static void display(J *target,const char *key,J *value,size_t limit) {
    const char *text=json_object_is_type(value,json_type_string) ? json_object_get_string(value) : "";
    size_t length=json_object_is_type(value,json_type_string) ? (size_t)json_object_get_string_len(value) : 0;
    if(length>limit) { length=limit; while(length && ((unsigned char)text[length]&0xc0)==0x80) length--; }
    char clipped[129]; if(length>=sizeof(clipped)) length=sizeof(clipped)-1;
    for(size_t i=0;i<length;i++) clipped[i]=(unsigned char)text[i]<32 || text[i]==127 ? ' ' : text[i];
    clipped[length]=0; put_string(target,key,clipped);
}
typedef struct { J *rows,*seen; } Online;
static bool normalize(J *value,void *context) {
    Online *online=context; uint64_t id=0; J *raw=member(value,"ID");
    if(json_object_is_type(raw,json_type_int)) { int64_t n=json_object_get_int64(raw); if(n<1 || n>2147483647) return false; id=(uint64_t)n; }
    else if(!decimal(string_value(raw),2147483647,&id) || !id) return false;
    if(!json_object_is_type(member(value,"Username"),json_type_string)) return false;
    char key[32]; snprintf(key,sizeof(key),"%llu",(unsigned long long)id);
    if(member(online->seen,key)) return false;
    put_bool(online->seen,key,true); J *row=json_object_new_object(); put_string(row,"id",key);
    display(row,"name",member(value,"Username"),64); display(row,"ip",member(value,"Remote IP"),64);
    display(row,"vpn_ip",member(value,"IPv4"),64);
    if(field_eq(row,"vpn_ip","")) display(row,"vpn_ip",member(value,"IPv6"),64);
    display(row,"since",member(value,"Last connected at"),64); display(row,"state",member(value,"State"),32);
    json_object_array_add(online->rows,row); return true;
}
static int compare_rows(const void *a,const void *b) {
    J *left=*(J *const *)a, *right=*(J *const *)b;
    long first=strtol(string_member(left,"id","0"),NULL,10),second=strtol(string_member(right,"id","0"),NULL,10);
    return first>second ? 1 : first<second ? -1 : 0;
}
bool occtl_supports_terminate(void) {
    const char *help_args[]={"/usr/bin/occtl","--help",NULL};
    const char *command_args[]={"/usr/bin/occtl","help",NULL};
    CommandOptions options={.timeout_ms=1000,.limit=COMMAND_LIMIT}; Text help={0},commands={0};
    (void)command_run(help_args,&options,&help);
    bool supported=help.data && strstr(help.data,"terminate user");
    if(!supported) {
        (void)command_run(command_args,&options,&commands);
        if(commands.data) text_add(&help,commands.data);
        supported=help.data && strstr(help.data,"terminate user");
    }
    text_free(&help); text_free(&commands); return supported;
}
int occtl_terminate_user(const char *name) {
    if(!username_valid(name)) return 127;
    const char *args[]={"/usr/bin/occtl","terminate","user",name,NULL};
    CommandOptions options={.timeout_ms=5000,.limit=COMMAND_LIMIT}; Text output={0};
    int status=command_run(args,&options,&output); text_free(&output); return status;
}
bool occtl_disconnect(const char *id,Error *error) {
    uint64_t number;
    if(!decimal(id,2147483647u,&number) || !number) return fail(error,"bad_request");
    char normalized[16]; snprintf(normalized,sizeof(normalized),"%u",(unsigned)number);
    const char *args[]={"/usr/bin/occtl","disconnect","id",normalized,NULL};
    CommandOptions options={.timeout_ms=5000,.limit=COMMAND_LIMIT}; Text output={0};
    bool ok=command_run(args,&options,&output)==0;
    for(const char *p=output.data;ok && p && *p;p++) if(!strncasecmp(p,"could not",9)) ok=false;
    text_free(&output); return ok || fail(error,"disconnect_failed");
}
J *occtl_online(void) {
    Online online={json_object_new_array(),json_object_new_object()};
    RowStream stream={.limit=4096,.consume=normalize,.context=&online};
    const char *args[]={"/usr/bin/occtl","-j","show","users",NULL};
    CommandOptions options={.timeout_ms=4000,.limit=64*1024*1024,.consume=rows_write,.context=&stream};
    bool ok=command_run(args,&options,NULL)==0 && rows_finish(&stream); rows_free(&stream); json_object_put(online.seen);
    J *result=json_object_new_object();
    if(!ok) { json_object_put(online.rows); online.rows=json_object_new_array(); put_bool(result,"online_error",true); }
    else json_object_array_sort(online.rows,compare_rows);
    json_object_object_add(result,"online",online.rows); return result;
}
static bool absent(J *row,void *context) {
    const char *name=string_value(member(row,"Username")); return name && *name && strcmp(name,context);
}
bool occtl_absent(const char *name) {
    RowStream stream={.limit=65536,.consume=absent,.context=(void *)name};
    const char *args[]={"/usr/bin/occtl","-j","show","sessions","all",NULL};
    CommandOptions options={.timeout_ms=5000,.limit=64*1024*1024,.consume=rows_write,.context=&stream};
    bool ok=command_run(args,&options,NULL)==0 && rows_finish(&stream); rows_free(&stream); return ok;
}
