/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "proxy_runtime.h"
#include "bus.h"
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define PORT_LIMIT 256
#define SOCKET_TABLE_LIMIT ((size_t)4194304)
typedef struct { const char *name,*table,*dns,*ingress; } ProxyRuntimeInfo;
static const ProxyRuntimeInfo entries[]={
    {"openclash","fw4","openclash_dns_redirect",NULL},
    {"nikki","nikki","lan_dns_hijack","lan_inbound_device"},
    {"momo","momo","lan_dns_hijack","lan_inbound_device"}
};
bool proxy_process_running(J *data,const char *name) {
    if(!name || !*name) return false;
    J *service=member(data,name),*instances=member(service,"instances"),*instance=member(instances,name);
    return flag(instance,"running");
}
static bool parse_port(J *value,unsigned *port) {
    uint64_t number=0;
    if(json_object_is_type(value,json_type_int)) number=json_object_get_uint64(value);
    else if(json_object_is_type(value,json_type_string)) {
        if(!decimal(json_object_get_string(value),65535,&number)) return false;
    } else if(json_object_is_type(value,json_type_double)) {
        double number_double=json_object_get_double(value);
        if(!isfinite(number_double) || number_double<1 || number_double>65535) return false;
        unsigned integer=(unsigned)number_double; if(number_double!=integer) return false;
        number=integer;
    } else return false;
    if(number<1 || number>65535) return false;
    *port=(unsigned)number; return true;
}
bool proxy_target_ports(J *data,const char *kind,unsigned *ports,size_t capacity,size_t *count) {
    if(!count) return false;
    *count=0;
    if(!kind || (strcmp(kind,"redirect") && strcmp(kind,"tproxy")) || !ports || !capacity) return false;
    J *rows=member(data,"nftables");
    if(!array_limit(rows,65536)) return false;
    for(size_t i=0;i<json_object_array_length(rows);i++) {
        J *rule=member(json_object_array_get_idx(rows,i),"rule"),*expressions=member(rule,"expr");
        if(!json_object_is_type(expressions,json_type_array)) continue;
        for(size_t j=0;j<json_object_array_length(expressions);j++) {
            J *redirect=member(json_object_array_get_idx(expressions,j),kind),*raw=member(redirect,"port"); unsigned port=0;
            if(!parse_port(raw,&port)) continue;
            bool duplicate=false; for(size_t k=0;k<*count;k++) if(ports[k]==port) duplicate=true;
            if(duplicate) continue;
            if(*count==capacity) return false;
            ports[(*count)++]=port;
        }
    }
    for(size_t i=0;i<*count;i++) for(size_t j=i+1;j<*count;j++) if(ports[j]<ports[i]) { unsigned swap=ports[i]; ports[i]=ports[j]; ports[j]=swap; }
    return true;
}
static bool hex_port(const char *start,const char *end,unsigned *port) {
    if(start==end || (size_t)(end-start)>4) return false;
    unsigned value=0;
    for(const char *p=start;p<end;p++) {
        unsigned char c=(unsigned char)*p; unsigned digit;
        if(c>='0'&&c<='9') digit=c-'0'; else if(c>='a'&&c<='f') digit=c-'a'+10;
        else if(c>='A'&&c<='F') digit=c-'A'+10; else return false;
        value=value*16+digit;
    }
    *port=value; return value>0;
}
bool proxy_proc_port_line(const char *line,unsigned *port,char state[3]) {
    if(!line || !port || !state) return false;
    const char *p=line; while(*p && isspace((unsigned char)*p)) p++;
    if(!isdigit((unsigned char)*p)) return false;
    while(isdigit((unsigned char)*p)) p++;
    if(*p++!=':') return false;
    while(*p && isspace((unsigned char)*p)) p++;
    const char *local=p; while(*p && !isspace((unsigned char)*p)) p++;
    const char *colon=NULL; for(const char *q=local;q<p;q++) if(*q==':') colon=q;
    if(!colon || !hex_port(colon+1,p,port)) return false;
    while(*p && isspace((unsigned char)*p)) p++;
    while(*p && !isspace((unsigned char)*p)) p++;
    while(*p && isspace((unsigned char)*p)) p++;
    if(strlen(p)<2 || !isxdigit((unsigned char)p[0]) || !isxdigit((unsigned char)p[1])) return false;
    state[0]=(char)toupper((unsigned char)p[0]); state[1]=(char)toupper((unsigned char)p[1]); state[2]=0; return true;
}
static void mark_port_line(const char *line,const char *wanted_state,unsigned char *found,const unsigned *ports,size_t count,size_t *remaining) {
    unsigned port; char state[3];
    if(!proxy_proc_port_line(line,&port,state) || strcmp(state,wanted_state) || found[port]) return;
    for(size_t j=0;j<count;j++) if(ports[j]==port) { found[port]=1; (*remaining)--; break; }
}
static bool scan_table(const char *path,const char *wanted_state,unsigned char *found,const unsigned *ports,size_t count,size_t *remaining) {
    int fd=open(path,O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK); if(fd<0) return false;
    struct stat st; if(fstat(fd,&st) || !S_ISREG(st.st_mode)) { close(fd); return false; }
    char chunk[4096],line[512]; size_t total=0,used=0; bool complete=true,overflow=false;
    for(;;) {
        ssize_t n=read(fd,chunk,sizeof(chunk));
        if(n<0) { if(errno==EINTR) continue; complete=false; break; }
        if(!n) { if(used && !overflow) { line[used]=0; mark_port_line(line,wanted_state,found,ports,count,remaining); } break; }
        total+=(size_t)n; if(total>SOCKET_TABLE_LIMIT) { complete=false; break; }
        for(ssize_t i=0;i<n;i++) {
            if(chunk[i]=='\n') {
                line[used]=0;
                if(!overflow) mark_port_line(line,wanted_state,found,ports,count,remaining);
                used=0; overflow=false;
                if(!*remaining) goto done;
            } else if(used+1<sizeof(line) && !overflow) line[used++]=chunk[i];
            else overflow=true;
        }
    }
done:
    if(close(fd)) complete=false;
    return complete;
}
static bool listeners_ready(const unsigned *ports,size_t count) {
    for(size_t protocol=0;protocol<2;protocol++) {
        unsigned char *found=calloc(65536,1); if(!found) return false;
        size_t remaining=count; const char *name=protocol ? "udp" : "tcp",*state=protocol ? "07" : "0A";
        for(size_t family=0;family<2 && remaining;family++) {
            Text path={0}; text_format(&path,"/proc/net/%s%s",name,family ? "6" : "");
            (void)scan_table(path.data,state,found,ports,count,&remaining); text_free(&path);
        }
        bool ready=!remaining; free(found); if(!ready) return false;
    }
    return true;
}
bool proxy_ready(const char *name,bool managed) {
    if(!name) return false;
    const ProxyRuntimeInfo *entry=NULL;
    for(size_t i=0;i<sizeof(entries)/sizeof(entries[0]);i++) if(!strcmp(name,entries[i].name)) entry=&entries[i];
    if(!entry) return false;
    J *input=json_object_new_object(); put_string(input,"name",name); Error error={0};
    J *data=bus_call("service","list",input,3000,&error); json_object_put(input);
    bool ready=data && proxy_process_running(data,name); json_object_put(data); if(!ready || !managed) return ready;
    if(entry->ingress) {
        const char *args[]={"/usr/sbin/nft","list","set","inet",entry->table,entry->ingress,NULL}; Text output={0};
        CommandOptions options={.timeout_ms=3000,.limit=COMMAND_LIMIT};
        ready=command_run(args,&options,&output)==0 && strstr(output.data ? output.data : "", "\"vpns*\"")!=NULL; text_free(&output);
        if(!ready) return false;
    }
    const char *args[]={"/usr/sbin/nft","-j","list","chain","inet",entry->table,entry->dns,NULL}; Text output={0};
    CommandOptions options={.timeout_ms=3000,.limit=COMMAND_LIMIT};
    int status=command_run(args,&options,&output); J *chain=status==0 ? parse_json(output.data,output.length,false,&error) : NULL; text_free(&output);
    unsigned ports[PORT_LIMIT]; size_t count=0;
    ready=chain && proxy_target_ports(chain,"redirect",ports,PORT_LIMIT,&count) && count>0 && listeners_ready(ports,count);
    json_object_put(chain); return ready;
}
