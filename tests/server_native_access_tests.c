/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "access_runtime.h"
#include "bus.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

static unsigned checks;
#define CHECK(x) do { checks++; if(!(x)) { fprintf(stderr,"check failed %s:%d: %s\n",__FILE__,__LINE__,#x); exit(1); } } while(0)
typedef struct { J *settings,*users; const char *root; unsigned calls; int failure; bool table_present; Text last; } Fixture;
static bool load(J **settings,J **users,J **dns,void *context,Error *error) {
    (void)error; Fixture *f=context; *settings=json_clone(f->settings); *users=json_clone(f->users); *dns=json_object_new_array(); return true;
}
static unsigned index_for(const char *device,void *context) { (void)context; return !strcmp(device,"vpns0") ? 9 : 0; }
static int execute(const char *const args[],unsigned timeout,Text *output,void *context) {
    (void)timeout; Fixture *f=context;
    CHECK(!strcmp(args[0],"/usr/sbin/nft")); f->calls++;
    if(!strcmp(args[1],"list")) {
        CHECK(!strcmp(args[2],"tables"));
        if(f->failure) return f->failure;
        if(f->table_present && output) text_add(output,"table inet lansyra_access\n");
        return 0;
    }
    CHECK(!strcmp(args[1],"-f")); File file={0}; Error error={0};
    CHECK(file_read(args[2],2*1024*1024,&file,&error) && file.exists);
    text_free(&f->last); text_add(&f->last,file.data); file_free(&file);
    if(!strncmp(f->last.data,"add element",11)) {
        SessionStore store={0}; CHECK(sessions_open(&store,f->root,&error)); CHECK(store.count>0);
    }
    return f->failure;
}
static J *settings(void) {
    J *s=settings_defaults(); put_string(s,"account_policy","1"); put_string(s,"home_network","192.168.19.0/24");
    put_string(s,"direct_gateway","192.168.19.1"); put_string(s,"direct_dns","192.168.19.1"); return s;
}
static void topology(void) {
    Error error={0}; J *s=settings(),*lan=json_tokener_parse("{\"up\":true,\"l3_device\":\"br-lan\",\"ipv4-address\":[{\"mask\":24,\"address\":\"192.168.19.254\"}]}");
    J *wan=json_tokener_parse("{\"up\":false}"); char device[16],address[16];
    CHECK(access_topology_read(s,lan,wan,device,address,&error) && !strcmp(device,"br-lan") && !strcmp(address,"192.168.19.254"));
    put_bool(wan,"up",true); CHECK(!access_topology_read(s,lan,wan,device,address,&error) && str_eq(error.code,"guard_side_router_only")); error.code=NULL; put_bool(wan,"up",false);
    put_string(lan,"l3_device","br-lan;bad"); CHECK(!access_topology_read(s,lan,wan,device,address,&error)); error.code=NULL; put_string(lan,"l3_device","br-lan");
    put_string(s,"direct_gateway","192.168.19.254"); CHECK(!access_topology_read(s,lan,wan,device,address,&error)); error.code=NULL;
    put_string(s,"direct_gateway","192.168.19.1"); put_bool(lan,"up",false); CHECK(!access_topology_read(s,lan,wan,device,address,&error));
    json_object_put(s); json_object_put(lan); json_object_put(wan);
}
static void events(const char *root) {
    Fixture f={.root=root,.table_present=true,.settings=settings(),.users=json_tokener_parse("[{\"name\":\"alice\",\"password\":\"$6$salt$hash\",\"access\":\"direct\"}]")};
    AccessRuntime r={.root=root,.load=load,.execute=execute,.ifindex=index_for,.context=&f}; Error error={0};
    J *env=json_tokener_parse("{\"ID\":\"17\",\"REASON\":\"connect\",\"USERNAME\":\"alice\",\"DEVICE\":\"vpns0\",\"IP_REMOTE\":\"10.77.0.20\"}");
    Pool pools[3]; CHECK(access_validate(f.settings,"all",pools,&error)); uint32_t ip=pools[0].first+20; char address[16];
    snprintf(address,sizeof(address),"%u.%u.%u.%u",ip>>24,(ip>>16)&255,(ip>>8)&255,ip&255); put_string(env,"IP_REMOTE",address);
    CHECK(access_handle(&r,env,&error)); CHECK(strstr(f.last.data,"add element inet lansyra_access direct { 9 . "));
    put_string(env,"ID","18"); CHECK(access_handle(&r,env,&error)); unsigned calls=f.calls;
    put_string(env,"REASON","disconnect"); put_string(env,"ID","17"); CHECK(access_handle(&r,env,&error)); CHECK(f.calls==calls);
    f.failure=1; put_string(env,"ID","18"); CHECK(!access_handle(&r,env,&error) && str_eq(error.code,"access_apply_failed")); error.code=NULL;
    SessionStore store={0}; CHECK(sessions_open(&store,root,&error)); J *row=sessions_get(&store,"18",&error); CHECK(row); json_object_put(row);
    f.failure=0; CHECK(access_handle(&r,env,&error)); CHECK(strstr(f.last.data,"destroy element")); CHECK(access_handle(&r,env,&error));
    put_string(env,"REASON","connect"); put_string(env,"ID","19"); f.failure=1; CHECK(!access_handle(&r,env,&error)); error.code=NULL;
    CHECK(sessions_open(&store,root,&error)); row=sessions_get(&store,"19",&error); CHECK(row); json_object_put(row);
    f.failure=0; CHECK(access_remove_user(&r,"alice",&error)); CHECK(sessions_open(&store,root,&error) && store.count==0);
    put_string(env,"ID","../escape"); CHECK(!access_handle(&r,env,&error)); error.code=NULL; put_string(env,"ID","20");
    put_string(env,"IPV6_REMOTE","::1"); calls=f.calls; CHECK(!access_handle(&r,env,&error) && str_eq(error.code,"access_denied")); CHECK(f.calls==calls); error.code=NULL; put_string(env,"IPV6_REMOTE","");
    put_string(json_object_array_get_idx(f.users,0),"group","bad:group"); CHECK(!access_handle(&r,env,&error)); error.code=NULL;
    put_string(json_object_array_get_idx(f.users,0),"group","*"); CHECK(access_handle(&r,env,&error));
    f.failure=124; CHECK(!access_stop_runtime(&r,&error)); error.code=NULL; CHECK(sessions_open(&store,root,&error) && store.count==1);
    f.failure=1; CHECK(!access_stop_runtime(&r,&error)); error.code=NULL; CHECK(sessions_open(&store,root,&error) && store.count==1);
    f.failure=0; f.table_present=false; unsigned calls_before=f.calls;
    CHECK(access_stop_runtime(&r,&error) && f.calls==calls_before+1);
    CHECK(sessions_open(&store,root,&error) && store.count==0);
    json_object_put(env); json_object_put(f.settings); json_object_put(f.users); text_free(&f.last);
}
static void stalled_bus(const char *root) {
    struct sockaddr_un address={.sun_family=AF_UNIX}; snprintf(address.sun_path,sizeof(address.sun_path),"%s/bus",root);
    int server=socket(AF_UNIX,SOCK_STREAM,0); CHECK(server>=0); CHECK(!bind(server,(struct sockaddr *)&address,sizeof(address))); CHECK(!listen(server,2));
    Error error={0}; uint64_t start=monotonic_ms();
    J *result=bus_call_socket(address.sun_path,"missing","status",NULL,150,&error);
    CHECK(!result && str_eq(error.code,"bus_unavailable") && monotonic_ms()-start<1500);
    close(server); CHECK(!unlink(address.sun_path));
}
int main(void) {
    char root[]="/tmp/lansyra-runtime-XXXXXX"; CHECK(mkdtemp(root)); topology(); events(root); stalled_bus(root);
    DIR *dir=opendir(root); CHECK(dir); struct dirent *entry;
    while((entry=readdir(dir))) { if(entry->d_name[0]=='.') continue; char path[512]; snprintf(path,sizeof(path),"%s/%s",root,entry->d_name); CHECK(!unlink(path)); }
    closedir(dir); CHECK(!rmdir(root)); printf("native access: %u checks passed\n",checks); return 0;
}
