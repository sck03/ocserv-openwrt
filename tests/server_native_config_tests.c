/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "proxy_config.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned checks;
#define CHECK(x) do { checks++; if(!(x)) { fprintf(stderr,"check failed at %s:%d: %s (error=%s)\n",__FILE__,__LINE__,#x,error.code ? error.code : "none"); exit(1); } } while(0)
static const char *original="// upstream header\nconst lan_inbound_device = [];\n// upstream tail\n";
static void load(Config *config,const char *name,const char *source) {
    Error error={0}; File file={.data=(char *)source,.length=strlen(source),.exists=true};
    CHECK(config_import(config,name,&file,&error));
}
static void reload(Config *config,const char *name) {
    Error error={0}; File file={0}; CHECK(config_export(config,name,&file,&error)); CHECK(config_import(config,name,&file,&error)); file_free(&file);
}
static J *settings(void) {
    J *s=settings_defaults(); put_string(s,"account_policy","1"); put_string(s,"home_network","192.168.19.0/24");
    put_string(s,"direct_gateway","192.168.19.1"); put_string(s,"direct_dns","192.168.19.1"); return s;
}
static void open_config(Config *config) {
    Error error={0}; CHECK(config_open(config,&error));
    load(config,"ocserv","config ocserv config\n"); load(config,"firewall","config defaults defaults\n option flow_offloading 1\n");
    for(size_t i=0;i<3;i++) load(config,proxy_providers[i].name,"config disabled config\n");
}
static bool fixture_read(const char *path,size_t limit,File *file,void *context,Error *error) {
    (void)limit; const char *content=context;
    if(strcmp(path,"/etc/nikki/ucode/hijack.ut") && strcmp(path,"/etc/momo/ucode/hijack.ut")) return fail(error,"unexpected_path");
    if(!content) { *file=(File){0}; return true; }
    *file=(File){.data=copy_string(content),.length=strlen(content),.exists=true}; return true;
}
static void test_offloading(void) {
    Error error={0}; Config c={0}; open_config(&c);
    J *plan=offloading_plan(&c,true,&error); CHECK(plan && flag(plan,"changed")); CHECK(field_eq(plan,"impact","disable"));
    CHECK(offloading_apply(&c,plan,&error)); json_object_put(plan);
    CHECK(str_eq(config_get(&c,"firewall","defaults","flow_offloading",NULL),"0"));
    CHECK(str_eq(config_get(&c,"firewall","defaults","flow_offloading_hw",NULL),"0"));
    plan=offloading_plan(&c,true,&error); CHECK(plan && !flag(plan,"changed")); json_object_put(plan);
    CHECK(config_string(&c,"firewall","defaults","flow_offloading_hw","1",&error));
    plan=offloading_plan(&c,false,&error); CHECK(plan && json_object_get_int(member(plan,"preserved"))==1);
    CHECK(offloading_apply(&c,plan,&error)); json_object_put(plan);
    CHECK(str_eq(config_get(&c,"firewall","defaults","flow_offloading",NULL),"1"));
    CHECK(str_eq(config_get(&c,"firewall","defaults","flow_offloading_hw",NULL),"1"));
    plan=offloading_plan(&c,false,&error); CHECK(plan && !flag(plan,"changed")); json_object_put(plan);
    load(&c,"ocserv","config ocserv config\nconfig ocserv_offloading broken\n option version 1\n option source defaults\n option software invalid\n option hardware absent\n");
    plan=offloading_plan(&c,true,&error); CHECK(!plan && str_eq(error.code,"offloading_state_invalid")); config_close(&c);
}
static void test_firewall(void) {
    Error error={0}; Config c={0}; open_config(&c); J *s=settings();
    J *flow=offloading_plan(&c,field_eq(s,"account_policy","1"),&error); CHECK(flow);
    CHECK(!firewall_matches(&c,s,flow,&error) && !error.code); CHECK(firewall_apply(&c,s,flow,NULL,&error)); json_object_put(flow);
    flow=offloading_plan(&c,field_eq(s,"account_policy","1"),&error); CHECK(firewall_matches(&c,s,flow,&error)); json_object_put(flow);
    CHECK(config_string(&c,"firewall","ocserv_account_policy","path","/etc/unrelated.nft",&error));
    put_string(s,"account_policy","0"); CHECK(!firewall_apply(&c,s,NULL,NULL,&error) && str_eq(error.code,"firewall_section_conflict"));
    CHECK(str_eq(config_get(&c,"firewall","ocserv_account_policy","path",NULL),"/etc/unrelated.nft"));
    json_object_put(s); config_close(&c);
}
static void test_openclash(void) {
    Error error={0}; Config c={0}; open_config(&c); J *s=settings();
    load(&c,"openclash","config openclash config\n option enable 1\n option enable_redirect_dns 1\n list lan_ac_black_ips 192.168.19.10\n list wan_ac_black_ips 192.168.88.0/24\n");
    J *plan=proxy_plan(&c,s,fixture_read,(void *)original,&error); CHECK(plan && !error.code); CHECK(field_eq(plan,"name","openclash"));
    CHECK(field_eq(member(plan,"marker"),"pool","10.77.0.0/24")); CHECK(!proxy_matches(&c,plan)); CHECK(proxy_apply(&c,plan,&error)); CHECK(proxy_matches(&c,plan)); json_object_put(plan);
    reload(&c,"openclash");
    plan=proxy_plan(&c,s,fixture_read,(void *)original,&error); CHECK(plan && proxy_matches(&c,plan)); json_object_put(plan);
    CHECK(config_delete(&c,"openclash","lansyra_accounts","before_format",&error));
    CHECK(!proxy_plan(&c,s,fixture_read,(void *)original,&error) && str_eq(error.code,"access_proxy_acl_conflict"));
    error.code=NULL; CHECK(config_string(&c,"openclash","lansyra_accounts","before_format","1",&error));
    /* An external DNS change and unrelated ACLs survive disabling the policy. */
    CHECK(config_string(&c,"openclash","config","enable_redirect_dns","0",&error)); put_string(s,"account_policy","0");
    plan=proxy_plan(&c,s,fixture_read,(void *)original,&error); CHECK(plan && !member(plan,"marker")); CHECK(proxy_apply(&c,plan,&error)); CHECK(proxy_matches(&c,plan)); json_object_put(plan);
    CHECK(str_eq(config_get(&c,"openclash","config","enable_redirect_dns",NULL),"0"));
    J *row=config_section(&c,"openclash","config"); CHECK(json_object_array_length(member(row,"lan_ac_black_ips"))==1);
    CHECK(json_object_array_length(member(row,"wan_ac_black_ips"))==1); json_object_put(row);
    CHECK(!config_get(&c,"openclash","lansyra_accounts",NULL,NULL));
    put_string(s,"account_policy","1"); CHECK(config_string(&c,"openclash","config","lan_ac_black_ips","10.78.0.1",&error));
    plan=proxy_plan(&c,s,fixture_read,(void *)original,&error); CHECK(!plan && str_eq(error.code,"access_proxy_acl_conflict"));
    error.code=NULL; CHECK(config_string(&c,"openclash","config","lan_ac_black_ips","10.78.0.1-10.78.0.10",&error));
    plan=proxy_plan(&c,s,fixture_read,(void *)original,&error); CHECK(!plan && str_eq(error.code,"access_proxy_acl_conflict"));
    error.code=NULL; CHECK(config_string(&c,"nikki","config","enabled","1",&error));
    plan=proxy_plan(&c,s,fixture_read,(void *)original,&error); CHECK(!plan && str_eq(error.code,"guard_proxy_conflict"));
    json_object_put(s); config_close(&c);
}
static void test_ucode(const char *name) {
    Error error={0}; Config c={0}; open_config(&c); J *s=settings();
    load(&c,name,"config service config\n option enabled 1\nconfig proxy proxy\n option enabled 0\n option lan_proxy 0\n option tcp_mode redirect\n option udp_mode tproxy\n list reserved_ip 192.168.88.0/24\nconfig lan_access_control user_rule\n option enabled 1\n list ip 192.168.19.5\n");
    J *plan=proxy_plan(&c,s,fixture_read,(void *)original,&error); CHECK(plan && !error.code); CHECK(!proxy_matches(&c,plan)); CHECK(proxy_apply(&c,plan,&error));
    char *changed=copy_string(string_member(member(plan,"file"),"after","")); json_object_put(plan);
    reload(&c,name);
    plan=proxy_plan(&c,s,fixture_read,changed,&error); CHECK(plan && proxy_matches(&c,plan)); json_object_put(plan);
    CHECK(str_eq(config_get(&c,name,"proxy","enabled",NULL),"1"));
    J *order=config_sections(&c,name,"lan_access_control"); CHECK(json_object_array_length(order)==3); CHECK(field_eq(json_object_array_get_idx(order,0),".name","lansyra_accounts_direct"));
    CHECK(field_eq(json_object_array_get_idx(order,1),".name","lansyra_accounts_proxy")); json_object_put(order);
    CHECK(config_string(&c,name,"proxy","ipv4_proxy","external",&error)); put_string(s,"account_policy","0");
    plan=proxy_plan(&c,s,fixture_read,changed,&error); CHECK(plan && !member(plan,"marker")); CHECK(field_eq(member(plan,"file"),"after",original));
    CHECK(proxy_apply(&c,plan,&error)); json_object_put(plan);
    CHECK(str_eq(config_get(&c,name,"proxy","enabled",NULL),"0")); CHECK(str_eq(config_get(&c,name,"proxy","ipv4_proxy",NULL),"external"));
    CHECK(config_get(&c,name,"proxy","ipv4_dns_hijack",NULL)==NULL);
    order=config_sections(&c,name,"lan_access_control"); CHECK(json_object_array_length(order)==1 && field_eq(json_object_array_get_idx(order,0),".name","user_rule")); json_object_put(order);
    put_string(s,"account_policy","1"); plan=proxy_plan(&c,s,fixture_read,NULL,&error); CHECK(!plan && str_eq(error.code,"guard_proxy_template")); error.code=NULL;
    CHECK(config_string(&c,name,"lansyra_accounts_direct",NULL,"unrelated",&error));
    plan=proxy_plan(&c,s,fixture_read,(void *)original,&error); CHECK(!plan && str_eq(error.code,"access_proxy_acl_conflict"));
    free(changed); json_object_put(s); config_close(&c);
}
static void test_template(void) {
    Error error={0}; char *updated=proxy_template(original,false,&error); CHECK(updated && strstr(updated,"vpns*"));
    char *same=proxy_template(updated,false,&error); CHECK(same && !strcmp(same,updated)); free(same);
    char *restored=proxy_template(updated,true,&error); CHECK(restored && !strcmp(restored,original)); free(restored); free(updated);
    updated=proxy_template("const lan_inbound_device = [];\nconst lan_inbound_device = [];",false,&error); CHECK(!updated && str_eq(error.code,"guard_proxy_template")); error.code=NULL;
    updated=proxy_template("const lan_inbound_device = [\"custom\"];",false,&error); CHECK(!updated && str_eq(error.code,"guard_proxy_template"));
}
int main(void) {
    test_offloading(); test_firewall(); test_openclash(); test_ucode("nikki"); test_ucode("momo"); test_template();
    printf("native configuration: %u checks passed\n",checks); return 0;
}
