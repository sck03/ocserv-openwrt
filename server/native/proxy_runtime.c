/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "proxy_runtime.h"
#include "bus.h"
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define PORT_LIMIT 256
#define PORT_TOTAL (3 * PORT_LIMIT)
#define SOCKET_TABLE_LIMIT ((size_t)4194304)

bool proxy_process_running(J *data,const char *name) {
    const ProxyProvider *provider=proxy_provider(name);
    if(!provider) return false;
    J *instances=member(member(data,name),"instances");
    if(provider->enabled_option) return flag(member(instances,name),"running");
    if(json_object_is_type(instances,json_type_object)) {
        json_object_object_foreach(instances,key,value) { (void)key; if(flag(value,"running")) return true; }
    }
    return false;
}
static int port_compare(const void *a,const void *b) {
    unsigned x=*(const unsigned *)a,y=*(const unsigned *)b;
    return (x>y)-(x<y);
}
static bool parse_port(J *value,unsigned *port) {
    uint64_t number=0;
    if(json_object_is_type(value,json_type_int)) number=json_object_get_uint64(value);
    else if(json_object_is_type(value,json_type_string)) {
        if(!decimal(string_value(value),65535,&number)) return false;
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
    qsort(ports,*count,sizeof(*ports),port_compare);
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
typedef struct {
    unsigned ports[PORT_TOTAL];
    unsigned char found[PORT_TOTAL];
    size_t count;
    bool known[2];
} SocketEvidence;

static size_t port_index(const SocketEvidence *s,unsigned port) {
    const unsigned *entry=bsearch(&port,s->ports,s->count,sizeof(*entry),port_compare);
    return entry ? (size_t)(entry-s->ports) : s->count;
}
static void mark_port_line(const char *line,unsigned protocol,SocketEvidence *s,size_t *remaining) {
    unsigned port; char state[3];
    if(!proxy_proc_port_line(line,&port,state) || strcmp(state,protocol ? "07" : "0A")) return;
    size_t index=port_index(s,port); unsigned mask=1u<<protocol;
    if(index<s->count && !(s->found[index]&mask)) { s->found[index]|=mask; (*remaining)--; }
}
static bool scan_table(const char *path,unsigned protocol,SocketEvidence *s,size_t *remaining) {
    int fd=open(path,O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK); if(fd<0) return false;
    struct stat st; if(fstat(fd,&st) || !S_ISREG(st.st_mode)) { close(fd); return false; }
    char chunk[4096],line[512]; size_t total=0,used=0; bool complete=true,overflow=false;
    for(;;) {
        ssize_t n=read(fd,chunk,sizeof(chunk));
        if(n<0) { if(errno==EINTR) continue; complete=false; break; }
        if(!n) { if(used && !overflow) { line[used]=0; mark_port_line(line,protocol,s,remaining); } break; }
        total+=(size_t)n; if(total>SOCKET_TABLE_LIMIT) { complete=false; break; }
        for(ssize_t i=0;i<n;i++) {
            if(chunk[i]=='\n') {
                line[used]=0;
                if(!overflow) mark_port_line(line,protocol,s,remaining);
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
static void probe_listeners(SocketEvidence *s,const ProxyProbe *probe) {
    qsort(s->ports,s->count,sizeof(*s->ports),port_compare);
    size_t unique=0;
    for(size_t i=0;i<s->count;i++) if(!unique || s->ports[unique-1]!=s->ports[i]) s->ports[unique++]=s->ports[i];
    s->count=unique;
    for(unsigned protocol=0;protocol<2;protocol++) {
        size_t remaining=unique; s->known[protocol]=true;
        for(size_t family=0;family<2 && remaining;family++) {
            Text path={0}; text_format(&path,"%s/%s%s",probe->proc_net,protocol ? "udp" : "tcp",family ? "6" : "");
            if(!scan_table(path.data,protocol,s,&remaining)) s->known[protocol]=false;
            text_free(&path);
        }
    }
}
static bool default_installed(const char *name,void *context) {
    (void)context;
    Text path={0}; text_format(&path,"/etc/init.d/%s",name);
    bool installed=access(path.data,F_OK)==0; text_free(&path); return installed;
}
static J *default_services(const char *name,void *context) {
    (void)context;
    J *input=json_object_new_object(); put_string(input,"name",name); Error error={0};
    J *data=bus_call("service","list",input,3000,&error); json_object_put(input);
    return data;
}
static int default_command(const char *const *args,Text *output,void *context) {
    (void)context;
    CommandOptions options={.timeout_ms=3000,.limit=COMMAND_LIMIT};
    return command_run(args,&options,output);
}
static const ProxyProbe default_probe={.installed=default_installed,.service_list=default_services,
    .command=default_command,.proc_net="/proc/net"};

static bool provider_running(const ProxyProvider *provider,const ProxyProbe *probe) {
    J *data=probe->service_list(provider->name,probe->context);
    bool running=proxy_process_running(data,provider->name); json_object_put(data); return running;
}
const ProxyProvider *proxy_select_live(Config *config,const ProxyProbe *probe,Error *error) {
    if(!probe) probe=&default_probe;
    const ProxyProvider *selected=NULL;
    for(size_t i=0;i<PROXY_COUNT;i++) {
        const ProxyProvider *candidate=&proxy_providers[i]; const char *name=candidate->name; bool enabled;
        if(candidate->enabled_option) {
            if(!config_load(config,name,error)) return NULL;
            enabled=str_eq(config_get(config,name,"config",candidate->enabled_option,""),"1");
        } else enabled=probe->installed(name,probe->context) && provider_running(candidate,probe);
        if(enabled) {
            if(selected) { fail(error,"guard_proxy_conflict"); return NULL; }
            selected=candidate;
        }
    }
    return selected;
}
const ProxyProvider *proxy_detect_live(Config *config,const ProxyProbe *probe,Error *error) {
    if(!probe) probe=&default_probe;
    const ProxyProvider *selected=proxy_select_live(config,probe,error);
    const char *name=selected ? selected->name : NULL;
    if(selected && !selected->enabled_option) { fail(error,"guard_proxy_unsupported"); return NULL; }
    if(!selected || !probe->installed(name,probe->context) || !provider_running(selected,probe)) { fail(error,"guard_requires_proxy"); return NULL; }
    if(selected->ingress) {
        const char *tcp=config_get(config,name,"proxy","tcp_mode",NULL),*udp=config_get(config,name,"proxy","udp_mode",NULL);
        if(str_eq(config_get(config,name,"config","core_only",NULL),"1") ||
            !(str_eq(tcp,"redirect") || str_eq(tcp,"tproxy") || str_eq(tcp,"tun")) || !(str_eq(udp,"tproxy") || str_eq(udp,"tun"))) {
            fail(error,"guard_proxy_mode"); return NULL;
        }
    }
    return selected;
}
static bool ingress_ready(const ProxyProvider *provider,const ProxyProbe *probe) {
    if(!provider->ingress) return true;
    const char *args[]={"/usr/sbin/nft","list","set","inet",provider->table,provider->ingress,NULL}; Text output={0};
    bool ready=probe->command(args,&output,probe->context)==0 && output.data && strstr(output.data,"\"vpns*\"");
    text_free(&output); return ready;
}
static J *command_json(const ProxyProbe *probe,const char *const *args) {
    Text output={0}; Error ignored={0};
    /* nft represents verdicts such as return as null-valued expressions. */
    J *result=probe->command(args,&output,probe->context)==0 ? parse_json(output.data,output.length,true,&ignored) : NULL;
    text_free(&output); return result;
}
static bool chain_ports(const ProxyProvider *provider,const ProxyProbe *probe,const char *chain,const char *kind,
    unsigned ports[PORT_LIMIT],size_t *count) {
    const char *args[]={"/usr/sbin/nft","-j","list","chain","inet",provider->table,chain,NULL};
    J *data=command_json(probe,args);
    bool available=proxy_target_ports(data,kind,ports,PORT_LIMIT,count);
    json_object_put(data); if(!available) *count=0;
    return available;
}
bool proxy_ready(const char *name,bool managed) {
    const ProxyProvider *provider=proxy_provider(name); const ProxyProbe *probe=&default_probe;
    if(!provider || !provider->enabled_option || !provider_running(provider,probe)) return false;
    if(!managed) return true;
    SocketEvidence sockets={0};
    if(!ingress_ready(provider,probe) || !chain_ports(provider,probe,provider->dns,"redirect",sockets.ports,&sockets.count) || !sockets.count) return false;
    probe_listeners(&sockets,probe);
    for(size_t i=0;i<sockets.count;i++) if(sockets.found[i]!=3) return false;
    return true;
}
static void add_target(J *targets,const ProxyProvider *provider,const ProxyProbe *probe,SocketEvidence *s,
    const char *chain,const char *kind,const char *label) {
    J *target=json_object_new_object(),*ports=json_object_new_array(); size_t count=0;
    bool available=chain_ports(provider,probe,chain,kind,s->ports+s->count,&count);
    put_string(target,"label",label); put_bool(target,"available",available);
    for(size_t i=0;i<count;i++) {
        J *row=json_object_new_object(); put_int(row,"port",s->ports[s->count+i]); json_object_array_add(ports,row);
    }
    s->count+=count;
    json_object_object_add(target,"ports",ports); json_object_object_add(targets,chain,target);
}
static J *tun_status(Config *config,const char *name,const ProxyProbe *probe) {
    J *out=json_object_new_object(); uint64_t table;
    if(!decimal(config_get(config,name,"routing","tun_route_table","81"),UINT32_MAX,&table) || !table) return out;
    put_int(out,"table",(int64_t)table);
    char number[11]; snprintf(number,sizeof(number),"%u",(unsigned)table);
    const char *route_args[]={"/sbin/ip","-j","-4","route","show","table",number,NULL};
    J *routes=command_json(probe,route_args);
    if(json_object_is_type(routes,json_type_array)) {
        for(size_t i=0;i<json_object_array_length(routes);i++) {
            J *route=json_object_array_get_idx(routes,i); const char *device=string_value(member(route,"dev"));
            if(field_eq(route,"dst","default") && device) { put_string(out,"device",device); break; }
        }
    }
    json_object_put(routes);
    const char *rule_args[]={"/sbin/ip","-j","-4","rule","show",NULL};
    J *rules=command_json(probe,rule_args);
    if(json_object_is_type(rules,json_type_array)) {
        bool found=false;
        for(size_t i=0;i<json_object_array_length(rules);i++) {
            J *rule=json_object_array_get_idx(rules,i),*value=member(rule,"table"); uint64_t parsed=0;
            if(json_object_is_type(value,json_type_int)) parsed=json_object_get_uint64(value);
            else (void)decimal(string_value(value),UINT32_MAX,&parsed);
            if(parsed==table && member(rule,"fwmark")) { found=true; break; }
        }
        put_bool(out,"rule",found);
    }
    json_object_put(rules); return out;
}
J *proxy_diagnostics(Config *config,J *settings,const ProxyProbe *probe,Error *error) {
    if(!probe) probe=&default_probe;
    if(field_eq(settings,"account_policy","1") && field_eq(settings,"proxy_mode","gateway")) {
        J *out=json_object_new_object(); put_string(out,"mode","gateway"); put_string(out,"proxy","gateway");
        const char *gateway=string_value(member(settings,"proxy_gateway")),*dns=string_value(member(settings,"proxy_dns"));
        if(gateway) put_string(out,"gateway",gateway);
        if(dns) put_string(out,"dns",dns);
        return out;
    }
    const ProxyProvider *provider=proxy_select_live(config,probe,error);
    if(!provider) { fail(error,"guard_requires_proxy"); return NULL; }
    const char *name=provider->name;
    bool supported=provider->enabled_option!=NULL, running=!supported || provider_running(provider,probe);
    J *out=json_object_new_object(),*targets=json_object_new_object(); put_string(out,"proxy",name); put_string(out,"label",provider->label);
    put_bool(out,"supported",supported); put_bool(out,"running",running); json_object_object_add(out,"targets",targets);
    if(!running || !supported) return out;
    const char *tcp=NULL,*udp=NULL; bool modes=provider->ingress!=NULL;
    if(modes) {
        put_bool(out,"ingress_ready",ingress_ready(provider,probe));
        tcp=config_get(config,name,"proxy","tcp_mode",NULL); udp=config_get(config,name,"proxy","udp_mode",NULL);
        if(tcp) put_string(out,"tcp_mode",tcp);
        if(udp) put_string(out,"udp_mode",udp);
    }
    SocketEvidence sockets={0};
    add_target(targets,provider,probe,&sockets,provider->dns,"redirect","DNS");
    if(!modes || str_eq(tcp,"redirect")) add_target(targets,provider,probe,&sockets,provider->redirect,"redirect","Redirect");
    if(!modes || str_eq(tcp,"tproxy") || str_eq(udp,"tproxy")) add_target(targets,provider,probe,&sockets,provider->tproxy,"tproxy","TPROXY");
    probe_listeners(&sockets,probe);
    json_object_object_foreach(targets,chain,target) {
        (void)chain; J *ports=member(target,"ports");
        for(size_t i=0;i<json_object_array_length(ports);i++) {
            J *row=json_object_array_get_idx(ports,i); size_t index=port_index(&sockets,(unsigned)json_object_get_int(member(row,"port")));
            if(index==sockets.count) continue;
            for(unsigned p=0;p<2;p++) {
                bool found=(sockets.found[index]&(1u<<p))!=0;
                if(found || sockets.known[p]) put_bool(row,p ? "udp" : "tcp",found);
            }
        }
    }
    if(str_eq(tcp,"tun") || str_eq(udp,"tun")) json_object_object_add(out,"tun",tun_status(config,name,probe));
    return out;
}
