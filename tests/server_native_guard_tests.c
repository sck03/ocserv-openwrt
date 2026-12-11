/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "guard_ownership.h"
#include "guard_preflight.h"
#include "guard_state.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static unsigned checks;
#define CHECK(x) do { checks++; if(!(x)) { fprintf(stderr,"check failed %s:%d: %s\n",__FILE__,__LINE__,#x); exit(1); } } while(0)
#define ADMIN "192.0.2.10"
#define TOKEN "1234567890abcdef1234567890abcdef"

static const char firewall[]="config defaults defaults\n option flow_offloading '1'\n option flow_offloading_hw '1'\n";
static J *json(const char *source) {
    Error error={0}; J *out=parse_json(source,strlen(source),false,&error); CHECK(out && !error.code); return out;
}
static J *queued(void) {
    J *out=json("{\"version\":5,\"phase\":\"queued\",\"started\":false,\"was_running\":true,\"deadline\":240,\"token\":\"" TOKEN "\","
        "\"info\":{\"proxy\":\"openclash\",\"lan\":\"192.0.2.1\",\"admin\":\"" ADMIN "\",\"pool\":\"198.51.100.0\",\"prefix\":24,\"account_policy\":false,\"udp_enabled\":true},"
        "\"before\":{\"ocserv\":\"private password archive\",\"dhcp\":false,\"firewall\":false,\"openclash\":false,\"nikki\":false,\"momo\":false},"
        "\"ops\":[{\"package\":\"firewall\",\"id\":\"defaults\",\"key\":\"flow_offloading\",\"before\":\"1\",\"after\":\"0\"},"
        "{\"package\":\"firewall\",\"id\":\"defaults\",\"key\":\"flow_offloading_hw\",\"before\":\"1\",\"after\":\"0\"},"
        "{\"package\":\"firewall\",\"id\":\"lansyra_guard\",\"before\":false,\"after\":{\".type\":\"include\",\"path\":\"" GUARD_RULE_FILE "\",\"enabled\":\"1\"}}],"
        "\"files\":[{\"path\":\"" GUARD_LOCAL_FILE "\",\"before\":\"old\",\"after\":\"new\"},"
        "{\"path\":\"" GUARD_RULE_FILE "\",\"before\":false,\"after\":\"guard rules\"}]}");
    put_string(member(out,"before"),"firewall",firewall); return out;
}
static void invalid(J *state) {
    Error err={0}; CHECK(!guard_state_validate(state,&err) && str_eq(err.code,"guard_state_invalid")); json_object_put(state);
}
static void schema(void) {
    Error err={0}; J *state=queued(); CHECK(guard_state_validate(state,&err)); json_object_put(state);
    state=queued(); put_bool(state,"started",true); invalid(state);
    state=queued(); put_string(state,"version","5"); invalid(state);
    state=queued(); put_string(state,"token","not-a-token"); invalid(state);
    state=queued(); put_bool(member(state,"before"),"network",false); invalid(state);
    state=queued(); json_object_object_del(member(state,"before"),"firewall"); invalid(state);
    state=queued(); J *ops=member(state,"ops"); json_object_array_add(ops,json_clone(json_object_array_get_idx(ops,0))); invalid(state);
    state=queued(); ops=member(state,"ops");
    json_object_array_add(ops,json("{\"package\":\"firewall\",\"id\":\"defaults\",\"before\":false,\"after\":{\".type\":\"defaults\"}}")); invalid(state);
    state=queued(); put_string(json_object_array_get_idx(member(state,"ops"),0),"package","momo"); invalid(state);
    state=queued(); put_string(json_object_array_get_idx(member(state,"ops"),0),"id","../invalid"); invalid(state);
    state=queued(); put_bool(json_object_array_get_idx(member(state,"ops"),0),"after",true); invalid(state);
    state=queued(); put_string(json_object_array_get_idx(member(state,"files"),1),"path","/etc/config/network"); invalid(state);
    state=queued(); put_string(json_object_array_get_idx(member(state,"files"),1),"path",GUARD_LOCAL_FILE); invalid(state);
    state=queued(); put_string(member(state,"info"),"proxy","nikki"); invalid(state);
    state=queued(); put_string(member(state,"info"),"admin","::ffff:192.0.2.10"); invalid(state);
    state=queued(); put_bool(member(state,"info"),"account_policy",true); invalid(state);
    state=queued(); put_bool(member(state,"info"),"account_policy",true);
    put_string(member(state,"info"),"proxy_pool","203.0.113.0/24"); CHECK(guard_state_validate(state,&err)); json_object_put(state);
}
static void transitions(void) {
    Error err={0}; J *state=queued();
    CHECK(guard_next_work(state,0,false,&err)==GUARD_APPLY && guard_next_work(state,0,true,&err)==GUARD_RESTORE);
    CHECK(guard_next_work(state,240,false,&err)==GUARD_RESTORE);
    CHECK(!guard_transition(state,GUARD_START,240,NULL,NULL,&err) && str_eq(err.code,"guard_confirmation_expired")); err.code=NULL;
    CHECK(guard_transition(state,GUARD_START,100,NULL,NULL,&err) && flag(state,"started") && field_eq(state,"phase","applying"));
    CHECK(guard_next_work(state,101,false,&err)==GUARD_RESTORE);
    CHECK(!guard_transition(state,GUARD_DISABLE,101,NULL,NULL,&err) && str_eq(err.code,"busy")); err.code=NULL;
    CHECK(guard_transition(state,GUARD_APPLIED,120,NULL,NULL,&err) && field_eq(state,"phase","pending"));
    CHECK(json_object_get_int64(member(state,"deadline"))==240 && guard_next_work(state,239,false,&err)==GUARD_WAIT);
    CHECK(guard_next_work(state,240,false,&err)==GUARD_RESTORE && guard_next_work(state,130,true,&err)==GUARD_RESTORE);
    CHECK(!guard_transition(state,GUARD_CONFIRM,120,NULL,TOKEN,&err) && str_eq(err.code,"guard_confirmation_expired")); err.code=NULL;
    CHECK(!guard_transition(state,GUARD_CONFIRM,120,"192.0.2.11",TOKEN,&err)); err.code=NULL;
    CHECK(!guard_transition(state,GUARD_CONFIRM,120,ADMIN,"00000000000000000000000000000000",&err)); err.code=NULL;
    CHECK(!guard_transition(state,GUARD_CONFIRM,240,ADMIN,TOKEN,&err)); err.code=NULL;
    CHECK(guard_transition(state,GUARD_CONFIRM,239,ADMIN,TOKEN,&err) && field_eq(state,"phase","enabled") && !member(state,"token"));
    CHECK(guard_next_work(state,900,true,&err)==GUARD_IDLE);
    CHECK(!guard_transition(state,GUARD_CONFIRM,239,ADMIN,TOKEN,&err)); err.code=NULL;
    CHECK(guard_transition(state,GUARD_DISABLE,300,NULL,NULL,&err) && guard_next_work(state,300,false,&err)==GUARD_RESTORE);
    json_object_put(state); state=queued();
    CHECK(guard_transition(state,GUARD_DISABLE,10,NULL,NULL,&err) && !flag(state,"started") && !member(state,"token"));
    CHECK(guard_next_work(state,11,false,&err)==GUARD_RESTORE); json_object_put(state);
}
static void status(void) {
    char root[]="/tmp/lansyra-guard-test-XXXXXX"; CHECK(mkdtemp(root)); Error err={0}; Text path={0},last={0};
    text_format(&path,"%s/state.json",root); text_format(&last,"%s/result.json",root);
    J *out=guard_saved_status(root,ADMIN,130,true);
    CHECK(field_eq(out,"phase","disabled") && !flag(out,"enabled")); json_object_put(out);
    J *state=queued(); CHECK(guard_transition(state,GUARD_START,100,NULL,NULL,&err));
    CHECK(guard_transition(state,GUARD_APPLIED,120,NULL,NULL,&err)); put_string(state,"failure","private token in error message");
    CHECK(file_json_write(path.data,state,GUARD_STATE_LIMIT,&err));
    out=guard_saved_status(root,ADMIN,130,true);
    CHECK(field_eq(out,"phase","pending") && field_eq(out,"token",TOKEN) && field_eq(out,"proxy_label","OpenClash"));
    CHECK(field_eq(out,"pool","198.51.100.0/24") && field_eq(out,"reason","internal_error") && !member(out,"before"));
    json_object_put(out); json_object_put(state);
    out=guard_saved_status(root,"192.0.2.123",130,true); CHECK(!member(out,"token")); json_object_put(out);
    out=guard_saved_status(root,NULL,130,true); CHECK(!member(out,"token")); json_object_put(out);
    out=guard_saved_status(root,ADMIN,240,true); CHECK(!member(out,"token")); json_object_put(out);
    const char invalid_bytes[]="{\"version\":5,\"phase\":\"broken\"}";
    CHECK(file_write(path.data,invalid_bytes,strlen(invalid_bytes),GUARD_STATE_LIMIT,&err));
    out=guard_saved_status(root,ADMIN,130,true);
    CHECK(flag(out,"enabled") && field_eq(out,"phase","recovery_failed") && field_eq(out,"reason","guard_state_invalid") && !member(out,"token"));
    json_object_put(out); File readback={0}; CHECK(file_read(path.data,4096,&readback,&err) && str_eq(readback.data,invalid_bytes)); file_free(&readback);
    CHECK(file_remove(path.data,false,&err));
    state=json("{\"restored\":true,\"time\":1000,\"preserved\":2,\"failure\":\"guard_proxy_failed\",\"internal_archive\":\"secret\"}");
    CHECK(file_json_write(last.data,state,4096,&err)); json_object_put(state);
    out=guard_saved_status(root,ADMIN,130,true);
    CHECK(field_eq(out,"phase","disabled") && !member(member(out,"last"),"internal_archive") && field_eq(member(out,"last"),"failure","guard_proxy_failed"));
    json_object_put(out); CHECK(file_remove(last.data,false,&err) && !rmdir(root)); text_free(&path); text_free(&last);
}
static void ownership(void) {
    Config config={0}; Error err={0}; CHECK(config_open(&config,&err));
    File original={.exists=true,.data=(char *)firewall,.length=strlen(firewall)};
    CHECK(config_import(&config,"firewall",&original,&err)); J *state=queued(); size_t changed=0,preserved=0;
    CHECK(guard_merge_config(&config,state,"firewall",false,&changed,&preserved,&err) && changed==3 && !preserved);
    CHECK(str_eq(config_get(&config,"firewall","defaults","flow_offloading",NULL),"0"));
    CHECK(config_string(&config,"firewall","defaults","flow_offloading_hw","editor_override",&err));
    CHECK(config_string(&config,"firewall","lansyra_guard","enabled","0",&err));
    CHECK(guard_merge_config(&config,state,"firewall",true,&changed,&preserved,&err) && changed==2 && preserved==1);
    CHECK(str_eq(config_get(&config,"firewall","defaults","flow_offloading",NULL),"1"));
    CHECK(str_eq(config_get(&config,"firewall","defaults","flow_offloading_hw",NULL),"editor_override"));
    CHECK(!config_get(&config,"firewall","lansyra_guard",NULL,NULL));
    CHECK(!guard_merge_config(&config,state,"firewall",false,&changed,&preserved,&err) && str_eq(err.code,"stale_revision")); err.code=NULL;
    CHECK(config_import(&config,"firewall",&original,&err) && guard_merge_config(&config,state,"firewall",false,&changed,&preserved,&err));
    CHECK(config_string(&config,"firewall","lansyra_guard","path","/etc/other.nft",&err));
    CHECK(config_string(&config,"firewall","defaults",NULL,"replaced",&err));
    CHECK(guard_merge_config(&config,state,"firewall",true,&changed,&preserved,&err) && !changed && preserved==3);
    CHECK(str_eq(config_get(&config,"firewall","lansyra_guard","path",NULL),"/etc/other.nft"));
    J *corrupt=queued(); put_string(json_object_array_get_idx(member(corrupt,"ops"),0),"before","not-in-snapshot");
    CHECK(!guard_merge_config(&config,corrupt,"firewall",true,&changed,&preserved,&err) && str_eq(err.code,"guard_state_invalid"));
    json_object_put(corrupt);
    config_close(&config);
    J *files=member(state,"files"); File missing={0},next={0},value={.exists=true,.data="new",.length=3},edited={.exists=true,.data="editor",.length=6};
    CHECK(guard_file_change(&value,json_object_array_get_idx(files,0),true,&next)==GUARD_REPLACE && str_eq(next.data,"old"));
    CHECK(guard_file_change(&edited,json_object_array_get_idx(files,0),true,&next)==GUARD_PRESERVE && !next.exists);
    CHECK(guard_file_change(&missing,json_object_array_get_idx(files,0),false,&next)==GUARD_CONFLICT && !next.exists);
    CHECK(guard_file_change(&missing,json_object_array_get_idx(files,1),false,&next)==GUARD_REPLACE && str_eq(next.data,"guard rules"));
    value=next; CHECK(guard_file_change(&value,json_object_array_get_idx(files,1),true,&next)==GUARD_REPLACE && !next.exists);
    json_object_put(state);
}
static void eligibility(void) {
    Error err={0}; GuardInfo info={0}; J *settings=settings_defaults();
    put_string(settings,"ipaddr","198.51.100.0"); put_string(settings,"netmask","255.255.255.0");
    J *interfaces=json("{\"interface\":[{\"interface\":\"lan\",\"up\":true,\"l3_device\":\"br-lan\","
        "\"ipv4-address\":[{\"address\":\"192.0.2.1\",\"mask\":24}]}]}");
    J *http=json("[{\"listen_http\":[\"0.0.0.0:81\",\"0.0.0.0:80\"],\"listen_https\":\"[::]:8443\"}]"),*ssh=json("[{\"Port\":\"2222\"}]");
    CHECK(guard_parameters(settings,interfaces,http,ssh,ADMIN,&info,&err));
    CHECK(str_eq(info.device,"br-lan") && str_eq(info.lan_network,"192.0.2.0") && str_eq(info.admin,ADMIN) && str_eq(info.dns,"198.51.100.1"));
    CHECK(info.tcp==10443 && info.udp==10443 && info.management_count==6 && info.management[2]==81 && info.management[4]==2222 && info.management[5]==8443);
    put_string(settings,"admin",ADMIN); /* Browser fields cannot stand in for the transport peer. */
    CHECK(!guard_parameters(settings,interfaces,http,ssh,NULL,&info,&err) && str_eq(err.code,"guard_admin_not_lan")); err.code=NULL;
    CHECK(!guard_parameters(settings,interfaces,http,ssh,"192.0.2.1",&info,&err) && str_eq(err.code,"guard_admin_not_lan")); err.code=NULL;
    CHECK(!guard_parameters(settings,interfaces,http,ssh,"192.0.2.255",&info,&err) && str_eq(err.code,"guard_admin_not_lan")); err.code=NULL;
    CHECK(!guard_parameters(settings,interfaces,http,ssh,"203.0.113.10",&info,&err) && str_eq(err.code,"guard_admin_not_lan")); err.code=NULL;
    CHECK(!guard_parameters(settings,NULL,http,ssh,ADMIN,&info,&err) && str_eq(err.code,"guard_requires_lan")); err.code=NULL;
    J *rows=member(interfaces,"interface"),*lan=json_object_array_get_idx(rows,0),*wan=json("{\"interface\":\"wan\",\"up\":true}");
    json_object_array_add(rows,wan);
    CHECK(!guard_parameters(settings,interfaces,http,ssh,ADMIN,&info,&err) && str_eq(err.code,"guard_side_router_only")); err.code=NULL;
    put_string(wan,"up","0");
    CHECK(!guard_parameters(settings,interfaces,http,ssh,ADMIN,&info,&err) && str_eq(err.code,"guard_side_router_only")); err.code=NULL;
    put_bool(wan,"up",false);
    put_string(lan,"l3_device","br-\"bad");
    CHECK(!guard_parameters(settings,interfaces,http,ssh,ADMIN,&info,&err) && str_eq(err.code,"guard_requires_lan")); err.code=NULL;
    put_string(lan,"l3_device","br-lan"); put_string(settings,"port","8443");
    CHECK(!guard_parameters(settings,interfaces,http,ssh,ADMIN,&info,&err) && str_eq(err.code,"guard_port_conflict")); err.code=NULL;
    put_string(settings,"port","10443"); put_string(settings,"udp_port","65536");
    CHECK(!guard_parameters(settings,interfaces,http,ssh,ADMIN,&info,&err) && str_eq(err.code,"invalid_port")); err.code=NULL;
    put_string(settings,"udp_port","4443"); put_string(settings,"udp","0");
    CHECK(guard_parameters(settings,interfaces,http,ssh,ADMIN,&info,&err) && !info.udp_enabled && info.udp==4443);
    put_string(settings,"ipaddr","192.0.2.0");
    CHECK(!guard_parameters(settings,interfaces,http,ssh,ADMIN,&info,&err) && str_eq(err.code,"guard_pool_overlap")); err.code=NULL;
    put_string(settings,"ipaddr","198.51.100.0"); put_string(settings,"account_policy","1"); put_string(settings,"proxy_mode","gateway");
    CHECK(!guard_parameters(settings,interfaces,http,ssh,ADMIN,&info,&err) && str_eq(err.code,"guard_requires_adapter"));
    json_object_put(settings); json_object_put(interfaces); json_object_put(http); json_object_put(ssh);
}
int main(void) {
    schema(); transitions(); status(); ownership(); eligibility(); printf("%u native guard checks\n",checks); return 0;
}
