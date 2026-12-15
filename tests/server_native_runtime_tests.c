/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "runtime.h"
#include "network_config.h"
#include "settings_action.h"
#include "service.h"
#include "proxy_runtime.h"
#include "transaction.h"
#include "online.h"
#include "read_model.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static unsigned checks;
#define CHECK(x) do { checks++; if(!(x)) { fprintf(stderr,"check failed %s:%d: %s\n",__FILE__,__LINE__,#x); exit(1); } } while(0)
static J *json(const char *text) { Error error={0}; J *value=parse_json(text,strlen(text),false,&error); CHECK(value&&!error.code); return value; }
static void settings_action_tests(void) {
    Snapshot snapshot={0}; strcpy(snapshot.revision,"0123456789abcdef01234567"); File proxies[3]={0}; char token[25]={0};
    J *previous=json("{\"easy_public_url\":\"https://example.test\"}");
    J *values=json("{\"a\":\"x\"}"),*dns=json("[{\"ip\":\"1.1.1.1\"}]"),*routes=json("[]");
    J *proposed=settings_proposed(previous,values,dns,routes);
    CHECK(!strcmp(string_member(proposed,"route_mode",""),"all") && !strcmp(string_member(proposed,"easy_public_url",""),"https://example.test"));
    CHECK(json_object_array_length(member(proposed,"dns"))==1 && !strcmp(string_value(json_object_array_get_idx(member(proposed,"dns"),0)),"1.1.1.1"));
    CHECK(json_object_array_length(member(proposed,"routes"))==0);
    settings_impact_token(&snapshot,false,true,false,values,dns,routes,proxies,NULL,token);
    CHECK(!strcmp(token,"b775f806e768e16400000048"));
    J *ordered=json("{\"a\":\"x\",\"b\":\"y\"}"),*reordered=json("{\"b\":\"y\",\"a\":\"x\"}");
    J *other_dns=json("[{\"ip\":\"9.9.9.9\"}]"); char first[25]={0},second[25]={0},dns_token[25]={0},proxy_token[25]={0};
    settings_impact_token(&snapshot,false,true,false,ordered,dns,routes,proxies,NULL,first);
    settings_impact_token(&snapshot,false,true,false,reordered,dns,routes,proxies,NULL,second);
    CHECK(!strcmp(first,second));
    settings_impact_token(&snapshot,false,true,false,ordered,other_dns,routes,proxies,NULL,dns_token);
    CHECK(strcmp(first,dns_token)!=0);
    File proxy_snapshot[3]={0}; proxy_snapshot[0]=(File){.data="cfg",.length=3,.exists=true};
    settings_impact_token(&snapshot,false,true,false,ordered,dns,routes,proxy_snapshot,NULL,proxy_token);
    CHECK(strcmp(first,proxy_token)!=0);
    J *file_plan=json("{\"file\":{\"before\":\"template\"}}"); char template_token[25]={0};
    settings_impact_token(&snapshot,false,true,false,ordered,dns,routes,proxy_snapshot,file_plan,template_token);
    CHECK(strcmp(proxy_token,template_token)!=0);
    json_object_put(file_plan); json_object_put(ordered); json_object_put(reordered); json_object_put(other_dns);
    J *split=json("[{\"ip\":\"192.0.2.0\",\"netmask\":\"24\"}]");
    J *split_settings=settings_proposed(previous,values,dns,split);
    CHECK(!strcmp(string_member(split_settings,"route_mode",""),"split"));
    CHECK(!strcmp(string_value(json_object_array_get_idx(member(split_settings,"routes"),0)),"192.0.2.0/24"));
    json_object_put(previous); json_object_put(values); json_object_put(dns); json_object_put(routes); json_object_put(proposed); json_object_put(split); json_object_put(split_settings);
}
typedef struct { const char *prefix; int result,calls; } Fixture;
static int execute(const char *const args[],unsigned timeout,Text *output,void *context) {
    (void)output; Fixture *f=context; f->calls++;
    CHECK(timeout==10000 && !strcmp(args[0],"/usr/sbin/ocserv") && !strcmp(args[1],"--test-config") && !strcmp(args[2],"--config"));
    Text expected={0}; text_format(&expected,"%s.conf",f->prefix); CHECK(!strcmp(args[3],expected.data)); text_free(&expected);
    Text path={0}; File config={0},passwd={0}; Error error={0};
    text_format(&path,"%s.conf",f->prefix); CHECK(file_read(path.data,FILE_LIMIT,&config,&error) && config.exists); text_free(&path);
    text_format(&path,"%s.passwd",f->prefix); CHECK(file_read(path.data,FILE_LIMIT,&passwd,&error) && passwd.exists); text_free(&path);
    CHECK(strstr(config.data,f->prefix) && !strstr(config.data,"/var/etc/ocpasswd")); CHECK(!strcmp(passwd.data,"alice:*\n"));
    file_free(&config); file_free(&passwd); return f->result;
}
typedef struct { const char *expected,*action; int result,calls,invalidated; unsigned timeout; } ServiceFixture;
static int service_execute(const char *const args[],unsigned timeout,Text *output,void *context) {
    (void)output; ServiceFixture *f=context; f->calls++; f->timeout=timeout;
    CHECK(!strcmp(args[0],f->expected) && !strcmp(args[1],f->action) && !args[2]); return f->result;
}
static void service_invalidate(void *context) { ((ServiceFixture *)context)->invalidated++; }
static void service_tests(const char *root) {
    Text proc={0},pid={0},executable={0},init={0},expected={0},link={0};
    text_format(&proc,"%s/proc",root); text_format(&pid,"%s/ocserv.pid",root); text_format(&executable,"%s/proc/42",root);
    text_format(&init,"%s/init",root); text_format(&expected,"%s/ocserv",init.data);
    CHECK(!mkdir(proc.data,0700) && !mkdir(executable.data,0700) && !mkdir(init.data,0700));
    Error error={0}; CHECK(file_write(pid.data,"42\n",3,64,&error));
    text_format(&link,"%s/exe",executable.data); CHECK(!symlink("/usr/sbin/ocserv",link.data));
    ServiceRuntime runtime={.init_dir=init.data,.pid_file=pid.data,.proc_root=proc.data};
    CHECK(service_running_at(&runtime) && service_wait_at(&runtime,true,1,0,"service_failed",&error));
    CHECK(!service_wait_at(&runtime,false,2,0,"service_failed",&error) && str_eq(error.code,"service_failed")); error.code=NULL;
    CHECK(!unlink(link.data) && !symlink("/usr/sbin/ocserv (deleted)",link.data) && service_running_at(&runtime));
    CHECK(file_write(pid.data,"not-a-pid\n",10,64,&error) && !service_running_at(&runtime));
    ServiceFixture fixture={.expected=expected.data,.action="restart"}; runtime.execute=service_execute; runtime.context=&fixture;
    CHECK(service_command_at(&runtime,"ocserv",2,"restart",&error) && fixture.calls==1 && fixture.timeout==2000);
    CHECK(!service_command_at(&runtime,"../../attacker",2,"restart",&error) && str_eq(error.code,"bad_request") && fixture.calls==1); error.code=NULL;
    CHECK(!service_command_at(&runtime,"ocserv",2,"restart;id",&error) && str_eq(error.code,"bad_request") && fixture.calls==1); error.code=NULL;
    fixture.result=1; CHECK(!service_command_at(&runtime,"ocserv",2,"restart",&error) && str_eq(error.code,"service_failed") && fixture.calls==2); error.code=NULL;

    char version[64];
    CHECK(service_version_parse("OpenConnect VPN Server 1.6.1\nFeatures: ...",version) && !strcmp(version,"1.6.1"));
    CHECK(!service_version_parse("OpenConnect VPN ServerUnknown",version));
    CHECK(!service_version_parse("OpenConnect VPN Server \t",version));
    CHECK(service_version_supported("1.6.1") && service_version_supported("1.6.1-r5") && service_version_supported("2.0.0"));
    CHECK(!service_version_supported("1.6.0") && !service_version_supported("1.6") && !service_version_supported("unknown"));
    CHECK(file_write(pid.data,"42\n",3,64,&error) && service_running_at(&runtime));
    J *request=json("{\"command\":\"restart\",\"allow_restart\":\"true\"}");
    CHECK(!service_action_at(&runtime,request,service_invalidate,&error) && str_eq(error.code,"restart_confirmation_required") && fixture.calls==2);
    error.code=NULL; put_bool(request,"allow_restart",true); fixture.action="initcerts";
    CHECK(!service_action_at(&runtime,request,service_invalidate,&error) && str_eq(error.code,"certificate_init_failed") && fixture.calls==3 && fixture.timeout==90000 && !fixture.invalidated);
    error.code=NULL; put_string(request,"command","enable"); fixture.result=0; fixture.action="enable";
    J *effect=service_action_at(&runtime,request,service_invalidate,&error);
    CHECK(field_eq(effect,"effect","service_changed") && fixture.calls==4 && fixture.timeout==15000 && !fixture.invalidated);
    json_object_put(effect); json_object_put(request);
    request=json("{\"action\":\"unknown\"}");
    CHECK(!backend_action(request,NULL,&error) && str_eq(error.code,"bad_action")); error.code=NULL; json_object_put(request);
    CHECK(!unlink(link.data) && !unlink(pid.data) && !rmdir(executable.data) && !rmdir(init.data) && !rmdir(proc.data));
    text_free(&proc); text_free(&pid); text_free(&executable); text_free(&init); text_free(&expected); text_free(&link);
}
static void proxy_tests(void) {
    Error error={0}; const char *running_json="{\"openclash\":{\"instances\":{\"openclash\":{\"running\":true}}}}";
    J *running=parse_json(running_json,strlen(running_json),false,&error);
    CHECK(running && proxy_process_running(running,"openclash") && !proxy_process_running(running,"nikki")); json_object_put(running);
    const char *source="{\"nftables\":[{\"rule\":{\"expr\":[{\"redirect\":{\"port\":53}},{\"redirect\":{\"port\":\"5353\"}},{\"redirect\":{\"port\":53}},{\"redirect\":{\"port\":0}},{\"tproxy\":{\"port\":1234}}]}}]}";
    J *data=parse_json(source,strlen(source),false,&error); unsigned ports[4]; size_t count=0;
    CHECK(data && proxy_target_ports(data,"redirect",ports,4,&count) && count==2 && ports[0]==53 && ports[1]==5353);
    CHECK(proxy_target_ports(data,"tproxy",ports,4,&count) && count==1 && ports[0]==1234);
    CHECK(!proxy_target_ports(data,"redirect",ports,1,&count)); json_object_put(data);
    unsigned port=0; char state[3];
    CHECK(proxy_proc_port_line("  0: 0100007F:1F90 00000000:0000 0A 00000000:00000000 00:00000000 00000000 0 0 123\n",&port,state) && port==8080 && !strcmp(state,"0A"));
    CHECK(proxy_proc_port_line("  0: 00000000000000000000000000000000:0035 00000000000000000000000000000000:0000 07 00000000:00000000 00:00000000 00000000 0 0 124",&port,state) && port==53 && !strcmp(state,"07"));
    CHECK(!proxy_proc_port_line("not a socket row",&port,state));
}
typedef struct { const char *root; } TransactionFixture;
typedef struct { Text order; bool enabled,ready,fail_access; unsigned invalidated; } RecoveryFixture;
static void recovery_add(RecoveryFixture *f,const char *text) { text_add(&f->order,text); }
static bool recovery_command(const char *service,unsigned timeout,const char *action,Error *error,void *context) {
    (void)timeout; (void)error; RecoveryFixture *f=context; text_format(&f->order,"S:%s:%s;",service,action); return true;
}
static bool recovery_wait(bool expected,const char *code,Error *error,void *context) {
    (void)code; (void)error; RecoveryFixture *f=context; recovery_add(f,expected ? "W:1;" : "W:0;"); return true;
}
static bool recovery_access(Error *error,void *context) { RecoveryFixture *f=context; recovery_add(f,"A;"); return !f->fail_access || fail(error,"fixture_access_failed"); }
static bool recovery_firewall(Error *error,void *context) { (void)error; recovery_add(context,"F;"); return true; }
static bool recovery_proxy_enabled(const char *name,void *context) { (void)name; return ((RecoveryFixture *)context)->enabled; }
static bool recovery_proxy_ready(const char *name,void *context) { (void)name; RecoveryFixture *f=context; recovery_add(f,"P;"); return f->ready; }
static void recovery_invalidate(void *context) { RecoveryFixture *f=context; f->invalidated++; recovery_add(f,"I;"); }
static char *resolve_transaction(const char *name,void *context) {
    if(strcmp(name,"ocserv") && strcmp(name,"firewall") && strcmp(name,"user_alice")) return NULL;
    Text path={0}; text_format(&path,"%s/live/%s",((TransactionFixture *)context)->root,name); return text_take(&path);
}
static void firewall_repair(Snapshot *snapshot,const char *backup,const char *changed_url) {
    const char old_settings[]="config ocserv 'config'\n\toption account_policy '1'\n";
    const char old_firewall[]="config defaults 'new_defaults'\n\toption flow_offloading '1'\n";
    char *ocserv=resolve_transaction("ocserv",snapshot->journal.context),*firewall=resolve_transaction("firewall",snapshot->journal.context);
    Error error={0};
    file_free(&snapshot->source); file_free(&snapshot->firewall);
    CHECK(file_write(ocserv,old_settings,sizeof(old_settings)-1,FILE_LIMIT,&error) &&
        file_write(firewall,old_firewall,sizeof(old_firewall)-1,FILE_LIMIT,&error));
    CHECK(file_read(ocserv,FILE_LIMIT,&snapshot->source,&error) && file_read(firewall,FILE_LIMIT,&snapshot->firewall,&error));
    CHECK(config_open(&snapshot->uci,&error) && config_import(&snapshot->uci,"ocserv",&snapshot->source,&error) &&
        config_import(&snapshot->uci,"firewall",&snapshot->firewall,&error));
    J *settings=settings_defaults(); put_string(settings,"account_policy","1");
    CHECK(transaction_begin_at(snapshot,false,true,backup,NULL,&error));
    CHECK(settings_commit_firewall_repair(snapshot,settings,changed_url,&error));
    Config reopened={0}; File saved_settings={0},saved_firewall={0};
    CHECK(file_read(ocserv,FILE_LIMIT,&saved_settings,&error) && file_read(firewall,FILE_LIMIT,&saved_firewall,&error));
    CHECK(config_open(&reopened,&error) && config_import(&reopened,"ocserv",&saved_settings,&error) &&
        config_import(&reopened,"firewall",&saved_firewall,&error));
    if(changed_url) CHECK(str_eq(config_get(&reopened,"ocserv","config","easy_public_url",NULL),changed_url));
    CHECK(str_eq(config_get(&reopened,"firewall","new_defaults","flow_offloading",NULL),"0"));
    put_string(settings,"account_policy","0"); bool records_changed=false;
    CHECK(firewall_apply(&reopened,settings,&records_changed,&error) && records_changed);
    CHECK(str_eq(config_get(&reopened,"firewall","new_defaults","flow_offloading",NULL),"1") &&
        !config_get(&reopened,"firewall","new_defaults","flow_offloading_hw",NULL));
    config_close(&reopened); config_close(&snapshot->uci); file_free(&saved_settings); file_free(&saved_firewall); json_object_put(settings);
    CHECK(transaction_recover_journal(&snapshot->journal,false,NULL,&error));
    CHECK(file_read(ocserv,FILE_LIMIT,&saved_settings,&error) && str_eq(saved_settings.data,old_settings));
    CHECK(file_read(firewall,FILE_LIMIT,&saved_firewall,&error) && str_eq(saved_firewall.data,old_firewall));
    file_free(&saved_settings); file_free(&saved_firewall); free(ocserv); free(firewall);
}
static void transaction_tests(const char *root) {
    Text live={0},journal={0},backup={0},path={0}; text_format(&live,"%s/live",root); text_format(&journal,"%s/journal",root); text_format(&backup,"%s/backup",root); CHECK(!mkdir(live.data,0700));
    TransactionFixture fixture={.root=root}; Snapshot snapshot={0}; snapshot.journal=(Journal){.root=journal.data,.resolve=resolve_transaction,.context=&fixture};
    Error error={0}; text_format(&path,"%s/live/ocserv",root); CHECK(file_write(path.data,"old",3,FILE_LIMIT,&error));
    text_free(&path); text_format(&path,"%s/live/firewall",root); CHECK(file_write(path.data,"firewall-old",12,FILE_LIMIT,&error));
    CHECK(file_read(path.data,FILE_LIMIT,&snapshot.firewall,&error));
    text_free(&path); text_format(&path,"%s/live/ocserv",root);
    CHECK(file_read(path.data,FILE_LIMIT,&snapshot.source,&error)); File next={.data="new",.length=3,.exists=true};
    CHECK(transaction_begin_at(&snapshot,true,true,backup.data,NULL,&error) && transaction_commit_from(&snapshot,"ocserv",&snapshot.source,&next,&error));
    Text backup_file_path={0}; text_format(&backup_file_path,"%s/ocserv.uci",backup.data); File backup_file={0};
    CHECK(file_read(backup_file_path.data,FILE_LIMIT,&backup_file,&error) && backup_file.exists && !strcmp(backup_file.data,"old")); file_free(&backup_file); text_free(&backup_file_path);
    text_format(&backup_file_path,"%s/firewall.uci",backup.data);
    CHECK(file_read(backup_file_path.data,FILE_LIMIT,&backup_file,&error) && backup_file.exists && !strcmp(backup_file.data,"firewall-old")); file_free(&backup_file); text_free(&backup_file_path);
    const char *empty_backups[]={"ocserv.conf.template","ocserv.conf.local"};
    for(size_t i=0;i<2;i++) { text_format(&backup_file_path,"%s/%s",backup.data,empty_backups[i]); CHECK(file_read(backup_file_path.data,FILE_LIMIT,&backup_file,&error) && backup_file.exists && !backup_file.length); file_free(&backup_file); text_free(&backup_file_path); }
    CHECK(snapshot.source.exists && !strcmp(snapshot.source.data,"new"));
    CHECK(journal_mark(&snapshot.journal,"service",NULL,&error) && journal_mark(&snapshot.journal,"access",NULL,&error));
    CHECK(journal_mark(&snapshot.journal,"firewall",NULL,&error) && journal_mark(&snapshot.journal,"proxy","openclash",&error));
    RecoveryFixture recovery={.enabled=true,.ready=true};
    TransactionHooks hooks={.service_command=recovery_command,.service_wait=recovery_wait,.access_prepare=recovery_access,
        .firewall_check=recovery_firewall,.proxy_enabled=recovery_proxy_enabled,.proxy_ready=recovery_proxy_ready,
        .invalidate_online=recovery_invalidate,.context=&recovery};
    CHECK(transaction_recover_journal(&snapshot.journal,false,&hooks,&error));
    CHECK(recovery.invalidated==1 && !strcmp(recovery.order.data,"I;S:ocserv:stop;W:0;A;F;S:firewall:reload;S:openclash:restart;P;S:ocserv:restart;W:1;"));
    File current={0}; CHECK(file_read(path.data,FILE_LIMIT,&current,&error) && !strcmp(current.data,"old")); file_free(&current);
    file_free(&snapshot.source); CHECK(file_read(path.data,FILE_LIMIT,&snapshot.source,&error));
    CHECK(transaction_begin_at(&snapshot,false,false,backup.data,NULL,&error)); CHECK(file_write(path.data,"external",8,FILE_LIMIT,&error));
    CHECK(!transaction_commit_from(&snapshot,"ocserv",&snapshot.source,&next,&error) && str_eq(error.code,"stale_revision")); error.code=NULL;
    CHECK(journal_finish(&snapshot.journal,&error)); CHECK(file_read(path.data,FILE_LIMIT,&current,&error) && !strcmp(current.data,"external")); file_free(&current);
    text_free(&path); text_format(&path,"%s/live/user_alice",root); CHECK(file_write(path.data,"old-profile",11,FILE_LIMIT,&error));
    File before={0}; CHECK(file_read(path.data,FILE_LIMIT,&before,&error)); File profile={.data="new-profile",.length=11,.exists=true};
    CHECK(transaction_begin_at(&snapshot,false,false,backup.data,NULL,&error) && transaction_commit_from(&snapshot,"user_alice",&before,&profile,&error));
    CHECK(journal_mark(&snapshot.journal,"service",NULL,&error));
    size_t recorded=recovery.order.length;
    CHECK(transaction_recover_journal(&snapshot.journal,true,&hooks,&error) && recovery.order.length==recorded);
    CHECK(file_read(path.data,FILE_LIMIT,&current,&error) && file_equal(&current,&profile)); file_free(&current); file_free(&before);
    File previous={0}; CHECK(file_read(path.data,FILE_LIMIT,&previous,&error));
    CHECK(transaction_begin_at(&snapshot,false,false,backup.data,NULL,&error) && transaction_commit_from(&snapshot,"user_alice",&previous,&profile,&error));
    CHECK(journal_mark(&snapshot.journal,"access",NULL,&error)); recovery.fail_access=true;
    CHECK(!transaction_recover_journal(&snapshot.journal,false,&hooks,&error) && str_eq(error.code,"rollback_failed")); error.code=NULL;
    bool pending=false; CHECK(journal_pending(&snapshot.journal,&pending,&error) && pending);
    CHECK(file_read(path.data,FILE_LIMIT,&current,&error) && file_equal(&current,&previous)); file_free(&current);
    recovery.fail_access=false; CHECK(transaction_recover_journal(&snapshot.journal,false,&hooks,&error)); file_free(&previous);
    CHECK(file_remove(path.data,false,&error)); text_free(&path);
    text_format(&path,"%s/live/ocserv",root); CHECK(file_remove(path.data,false,&error)); text_free(&path);
    text_format(&path,"%s/state.json",journal.data); CHECK(file_write(path.data,"{}",2,FILE_LIMIT,&error));
    CHECK(!journal_restore(&snapshot.journal,false,&error) && str_eq(error.code,"rollback_failed") && !snapshot.journal.state); error.code=NULL;
    CHECK(file_remove(path.data,false,&error)); text_free(&path);
    const char *backup_names[]={"ocserv.uci","firewall.uci","ocserv.conf.template","ocserv.conf.local"};
    firewall_repair(&snapshot,backup.data,NULL);
    firewall_repair(&snapshot,backup.data,"https://vpn.example.test:10443");
    text_format(&path,"%s/live/ocserv",root); CHECK(file_remove(path.data,false,&error)); text_free(&path);
    for(size_t i=0;i<4;i++) { text_format(&path,"%s/%s",backup.data,backup_names[i]); CHECK(file_remove(path.data,false,&error)); text_free(&path); }
    text_format(&path,"%s/live/firewall",root); CHECK(file_remove(path.data,false,&error)); text_free(&path);
    snapshot_close(&snapshot); text_free(&recovery.order); CHECK(!rmdir(backup.data) && !rmdir(journal.data) && !rmdir(live.data)); text_free(&backup); text_free(&journal); text_free(&live);
}
typedef struct { uint64_t now; unsigned calls,id; bool invalidate_during_query,invalidate_during_read; OnlineCache *cache; } OnlineFixture;
static uint64_t online_clock(void *context) {
    OnlineFixture *fixture=context;
    if(fixture->invalidate_during_read) {
        fixture->invalidate_during_read=false;
        CHECK(online_cache_invalidate(fixture->cache));
    }
    return fixture->now;
}
static J *online_query(void *context) {
    OnlineFixture *fixture=context; fixture->calls++;
    J *value=json_object_new_object(),*rows=json_object_new_array(),*row=json_object_new_object(); char id[16];
    snprintf(id,sizeof(id),"%u",fixture->id); put_string(row,"id",id); put_string(row,"name","fixture");
    put_string(row,"ip","192.0.2.1"); put_string(row,"vpn_ip","10.77.0.2"); put_string(row,"since","now");
    put_string(row,"state","connected"); json_object_array_add(rows,row); json_object_object_add(value,"online",rows);
    put_bool(value,"online_error",false);
    if(fixture->invalidate_during_query) { fixture->invalidate_during_query=false; (void)online_cache_invalidate(fixture->cache); }
    return value;
}
static void online_tests(const char *root) {
    Text directory={0},blocked={0}; text_format(&directory,"%s/online",root); CHECK(!mkdir(directory.data,0700));
    OnlineFixture fixture={.now=1000,.id=1}; OnlineCache cache={.root=directory.data,.query=online_query,.clock=online_clock,.context=&fixture,.ttl_seconds=5}; fixture.cache=&cache;
    Error error={0}; J *value=online_cache_status(&cache,false,false,ONLINE_DETAILS,&error);
    CHECK(value && !strcmp(string_member(value,"online_version",""),"stopped") && fixture.calls==0); json_object_put(value);
    value=online_cache_status(&cache,true,false,ONLINE_DETAILS,&error); const char *first=string_member(value,"online_version",""); char version[33]; snprintf(version,sizeof(version),"%s",first);
    CHECK(value && fixture.calls==1 && json_object_get_int(member(value,"online_count"))==1 && strlen(version)==32); json_object_put(value);
    value=online_cache_status(&cache,true,false,ONLINE_DETAILS,&error); CHECK(value && fixture.calls==1 && !strcmp(string_member(value,"online_version",""),version)); json_object_put(value);
    fixture.now+=5001; fixture.id=2; value=online_cache_status(&cache,true,false,ONLINE_DETAILS,&error);
    CHECK(value && fixture.calls==2 && strcmp(string_member(value,"online_version",""),version)); snprintf(version,sizeof(version),"%s",string_member(value,"online_version","")); json_object_put(value);
    value=online_cache_status(&cache,true,true,ONLINE_DETAILS,&error); CHECK(value && fixture.calls==3 && !strcmp(string_member(value,"online_version",""),version)); json_object_put(value);
    value=online_cache_status(&cache,true,false,ONLINE_DETAILS,&error); CHECK(value && fixture.calls==3); json_object_put(value);
    CHECK(online_cache_invalidate(&cache)); value=online_cache_status(&cache,true,false,ONLINE_DETAILS,&error); CHECK(value && fixture.calls==4); json_object_put(value);
    fixture.id=3; fixture.invalidate_during_query=true; value=online_cache_status(&cache,true,true,ONLINE_DETAILS,&error); CHECK(value && fixture.calls==5); json_object_put(value);
    value=online_cache_status(&cache,true,false,ONLINE_DETAILS,&error); CHECK(value && fixture.calls==6); json_object_put(value);
    Text cache_file={0},marker={0}; text_format(&cache_file,"%s/query-online.json",directory.data); text_format(&marker,"%s/query-online.generation",directory.data);
    CHECK(file_write(cache_file.data,"{",1,4096,&error));
    value=online_cache_status(&cache,true,false,ONLINE_SUMMARY,&error);
    CHECK(value && fixture.calls==6 && !member(value,"online") && json_object_get_int(member(value,"online_count"))==1);
    char summary_version[33]; snprintf(summary_version,sizeof(summary_version),"%s",string_member(value,"online_version","")); json_object_put(value);
    value=online_cache_status(&cache,true,false,ONLINE_DETAILS,&error);
    CHECK(value && fixture.calls==7 && !error.code && field_eq(value,"online_version",summary_version)); json_object_put(value);
    CHECK(file_write(marker.data,"invalid",7,32,&error)); value=online_cache_status(&cache,true,false,ONLINE_DETAILS,&error);
    CHECK(value && fixture.calls==8 && !error.code); json_object_put(value); text_free(&cache_file); text_free(&marker);
    fixture.id=4; fixture.invalidate_during_read=true;
    value=online_cache_status(&cache,true,false,ONLINE_SUMMARY,&error);
    CHECK(value && fixture.calls==9 && !field_eq(value,"online_version",summary_version)); json_object_put(value);
    text_format(&blocked,"%s/not-a-directory",root); CHECK(file_write(blocked.data,"x",1,8,&error));
    OnlineCache unavailable={.root=blocked.data,.query=online_query,.clock=online_clock,.context=&fixture,.ttl_seconds=5};
    value=online_cache_status(&unavailable,true,false,ONLINE_DETAILS,&error); CHECK(value && !error.code); json_object_put(value);
    CHECK(file_remove(blocked.data,false,&error)); text_free(&blocked);
    const char *suffixes[]={".json",".summary.json",".generation",".lock"};
    for(size_t i=0;i<sizeof(suffixes)/sizeof(*suffixes);i++) { Text path={0}; text_format(&path,"%s/query-online%s",directory.data,suffixes[i]); CHECK(file_remove(path.data,false,&error)); text_free(&path); }
    CHECK(!rmdir(directory.data)); text_free(&directory);
}
static void check_absent(const char *prefix) {
    const char *suffix[]={".conf",".passwd"};
    for(size_t i=0;i<2;i++) { Text path={0}; File file={0}; Error error={0}; text_format(&path,"%s%s",prefix,suffix[i]); CHECK(file_read(path.data,FILE_LIMIT,&file,&error) && !file.exists); file_free(&file); text_free(&path); }
}
static void read_model_tests(const char *root) {
    Text path={0}; text_format(&path,"%s/apk-fixture",root); Error error={0}; char version[65];
    const char installed[]="P:other-package\nV:2.0\n\nP:luci-app-ocserv-easy\nT:large description\nV:0.17.0-r1\n\nP:another\nV:3.0\n";
    CHECK(file_write(path.data,installed,sizeof(installed)-1,FILE_LIMIT,&error));
    CHECK(read_package_version(path.data,version) && !strcmp(version,"0.17.0-r1"));
    const char *invalid[]={"P:luci-app-ocserv-easy\n\nV:0.17.0-r1\n","P:luci-app-ocserv-easy\nV:0.17.0-r1", "P:luci-app-ocserv-easy\nV:do not print\n"};
    for(size_t i=0;i<sizeof(invalid)/sizeof(invalid[0]);i++) {
        CHECK(file_write(path.data,invalid[i],strlen(invalid[i]),FILE_LIMIT,&error) && !read_package_version(path.data,version));
    }
    CHECK(!unlink(path.data)); text_free(&path);
    CHECK(str_eq(mptcp_policy("\t 1\n",4),"enabled") && str_eq(mptcp_policy("0\n",2),"disabled"));
    CHECK(str_eq(mptcp_policy("1\000\n",3),"unavailable") && str_eq(mptcp_policy(NULL,0),"unavailable"));

    Snapshot snapshot={.firewall={.exists=true}}; CHECK(config_open(&snapshot.uci,&error));
    File oc={.data="config ocserv 'config'\n  option auth 'plain'\n",.exists=true}; oc.length=strlen(oc.data);
    File fw={.data="config defaults 'managed'\n",.exists=true}; fw.length=strlen(fw.data);
    CHECK(config_import(&snapshot.uci,"ocserv",&oc,&error) && config_import(&snapshot.uci,"firewall",&fw,&error));
    snapshot.config=config_section(&snapshot.uci,"ocserv","config");
    snapshot.users=json("[{\"id\":\"user1\",\"name\":\"alice\",\"group\":\"*\",\"password\":\"do-not-expose-this\",\"access\":\"direct\"}]");
    snapshot.dns=json("[{\"ip\":\"1.1.1.1\"}]"); snapshot.routes=json("[]"); strcpy(snapshot.revision,"expected-version");
    ReadCapabilities runtime={.version="1.6.1",.ui_version="0.17.0-r1",.mptcp="enabled",.autostart=true};
    J *out=project_configuration(&snapshot,NULL,&runtime); J *permissions=member(out,"permissions");
    CHECK(!flag(permissions,"write") && !flag(permissions,"settings") && !flag(permissions,"guard"));
    CHECK(flag(out,"supported") && flag(out,"settings_supported") && flag(out,"autostart") && flag(out,"firewall_sync"));
    CHECK(field_eq(out,"revision","expected-version") && field_eq(out,"ui_version","0.17.0-r1"));
    CHECK(array_limit(member(out,"client_targets"),5) && json_object_array_length(member(out,"client_targets"))==5);
    CHECK(!strstr(json_object_to_json_string(out),"do-not-expose-this"));
    json_object_put(out);
    BackendPermissions rights={.write=true,.guard=true};
    out=project_configuration(&snapshot,&rights,&runtime); permissions=member(out,"permissions");
    CHECK(flag(permissions,"write") && !flag(permissions,"settings") && !flag(permissions,"guard"));
    json_object_put(out);
    out=project_diagnostics(&snapshot,&runtime,true);
    CHECK(flag(out,"running") && flag(out,"supported") && flag(out,"settings_supported"));
    CHECK(json_object_get_int(member(out,"accounts"))==1 && json_object_get_int(member(out,"password_resets"))==1);
    CHECK(json_object_get_int(member(out,"dns_entries"))==1 && json_object_get_int(member(out,"split_routes"))==0);
    const char *reported=json_object_to_json_string(out);
    CHECK(!strstr(reported,"alice") && !strstr(reported,"do-not-expose-this") && !strstr(reported,"1.1.1.1"));
    json_object_put(out); snapshot_close(&snapshot);
    CHECK(!backend_query("unknown",NULL,NULL,NULL,&error) && str_eq(error.code,"bad_request"));
}
int main(void) {
    settings_action_tests(); char root[]="/tmp/lansyra-runtime-XXXXXX"; CHECK(mkdtemp(root)); service_tests(root); proxy_tests(); transaction_tests(root); online_tests(root); read_model_tests(root);
    Text prefix={0}; text_format(&prefix,"%s/preflight",root);
    Fixture fixture={.prefix=prefix.data}; RuntimeRunner runner={.execute=execute,.context=&fixture};
    const char *config="auth = \"plain[passwd=/var/etc/ocpasswd]\"\n"; Error error={0};
    CHECK(runtime_check_at(config,"alice:*\n",prefix.data,&runner,&error) && fixture.calls==1); check_absent(prefix.data);
    fixture.result=1; CHECK(!runtime_check_at(config,"alice:*\n",prefix.data,&runner,&error) && str_eq(error.code,"config_check_failed")); error.code=NULL; check_absent(prefix.data);
    CHECK(!runtime_check_at(config,"alice:*\n","/tmp/../unsafe",&runner,&error) && str_eq(error.code,"bad_request") && fixture.calls==2); error.code=NULL;
    Text path={0}; text_format(&path,"%s.conf",prefix.data); CHECK(file_write(path.data,"preserve",8,FILE_LIMIT,&error)); text_free(&path);
    text_format(&path,"%s.passwd",prefix.data); CHECK(file_write(path.data,"private",7,FILE_LIMIT,&error)); text_free(&path);
    CHECK(!runtime_check_at("auth = \"plain[passwd=/etc/passwd]\"\n","alice:*\n",prefix.data,&runner,&error) && str_eq(error.code,"custom_auth_file") && fixture.calls==2); error.code=NULL;
    File preserved={0}; text_format(&path,"%s.conf",prefix.data); CHECK(file_read(path.data,FILE_LIMIT,&preserved,&error) && !strcmp(preserved.data,"preserve")); file_free(&preserved); CHECK(file_remove(path.data,false,&error)); text_free(&path);
    text_format(&path,"%s.passwd",prefix.data); CHECK(file_read(path.data,FILE_LIMIT,&preserved,&error) && !strcmp(preserved.data,"private")); file_free(&preserved); CHECK(file_remove(path.data,false,&error)); text_free(&path);
    check_absent(prefix.data);
    CHECK(!rmdir(root)); text_free(&prefix); printf("native runtime: %u checks passed\n",checks); return 0;
}
