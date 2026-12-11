/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "proxy_runtime.h"
#include "proxy_lifecycle.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static unsigned checks;
#define CHECK(x) do { checks++; if(!(x)) { fprintf(stderr,"check failed %s:%d: %s\n",__FILE__,__LINE__,#x); exit(1); } } while(0)

typedef struct {
    bool managed,managed_installed,external,no_ingress,no_tproxy,invalid_route,unknown_rule;
    unsigned services,commands;
} Fixture;

static bool installed(const char *name,void *context) {
    Fixture *f=context;
    return (f->external && str_eq(name,"passwall")) || (f->managed_installed && str_eq(name,"nikki"));
}
static J *service_list(const char *name,void *context) {
    Fixture *f=context; f->services++;
    J *root=json_object_new_object(),*service=json_object_new_object(),*instances=json_object_new_object(),*instance=json_object_new_object();
    json_object_object_add(root,name,service); json_object_object_add(service,"instances",instances);
    bool external=str_eq(name,"passwall");
    json_object_object_add(instances,external || !f->managed ? "unrelated_instance" : name,instance);
    put_bool(instance,"running",true); return root;
}
static int command(const char *const *argv,Text *out,void *context) {
    Fixture *f=context; f->commands++;
    if(str_eq(argv[0],"/usr/sbin/nft")) {
        if(str_eq(argv[1],"list")) {
            CHECK(str_eq(argv[2],"set") && str_eq(argv[3],"inet") && str_eq(argv[4],"nikki") && str_eq(argv[5],"lan_inbound_device") && !argv[6]);
            text_add(out,f->no_ingress ? "elements = { \"br-lan\" }" : "elements = { \"vpns*\" }"); return 0;
        }
        CHECK(str_eq(argv[1],"-j") && str_eq(argv[2],"list") && str_eq(argv[3],"chain") && str_eq(argv[4],"inet") && str_eq(argv[5],"nikki") && !argv[7]);
        if(str_eq(argv[6],"lan_dns_hijack")) {
            text_add(out,"{\"nftables\":[{\"rule\":{\"expr\":[{\"redirect\":{\"port\":\"5353\"}},{\"redirect\":{\"port\":53}},{\"redirect\":{\"port\":53}}]}},{\"rule\":{\"expr\":[{\"return\":null}]}}]}");
            return 0;
        }
        if(str_eq(argv[6],"lan_redirect")) {
            text_add(out,"{\"nftables\":[{\"rule\":{\"expr\":[{\"redirect\":{\"port\":53}}]}}]}"); return 0;
        }
        CHECK(str_eq(argv[6],"lan_tproxy"));
        if(f->no_tproxy) return 1;
        text_add(out,"{\"nftables\":[{\"rule\":{\"expr\":[{\"tproxy\":{\"port\":1234}}]}}]}"); return 0;
    }
    CHECK(str_eq(argv[0],"/sbin/ip") && str_eq(argv[1],"-j") && str_eq(argv[2],"-4") && str_eq(argv[4],"show"));
    if(str_eq(argv[3],"route")) {
        CHECK(str_eq(argv[5],"table") && str_eq(argv[6],"81") && !argv[7]);
        text_add(out,f->invalid_route ? "{}" : "[{\"dst\":\"10.0.0.0/8\",\"dev\":\"lan\"},{\"dst\":\"default\",\"dev\":\"tun0\"}]");
    } else {
        CHECK(str_eq(argv[3],"rule") && !argv[5]);
        if(f->unknown_rule) return 1;
        text_add(out,"[{\"table\":81},{\"table\":\"81\",\"fwmark\":\"0x81\"}]");
    }
    return 0;
}
static void load(Config *c,const char *name,const char *source) {
    Error error={0}; File file={.data=(char *)source,.length=strlen(source),.exists=true};
    CHECK(config_import(c,name,&file,&error));
}
static void table(const char *root,const char *name,const char *content) {
    Text path={0}; Error error={0}; text_format(&path,"%s/%s",root,name);
    if(content) CHECK(file_write(path.data,content,strlen(content),FILE_LIMIT,&error));
    else CHECK(!unlink(path.data));
    text_free(&path);
}

static void ingress(void) {
    char source[]="config proxy 'proxy'\n option enabled '0'\n option tcp_mode 'tproxy'\n"
        "config lan_access_control 'first'\n option enabled '1'\n list ip '192.0.2.0/24'\n"
        "config lan_access_control 'lansyra_vpn'\n list mac '00:01:02:03:04:05'\n option label 'preserve me'\n";
    Error error={0}; Config config={0}; Pool pool={0}; bool changed=false;
    File input={.data=source,.length=strlen(source),.exists=true};
    CHECK(config_open(&config,&error) && config_import(&config,"nikki",&input,&error));
    CHECK(pool4("198.51.100.0","255.255.255.0",&pool,&error));
    const ProxyProvider *provider=proxy_provider("nikki");
    CHECK(proxy_ingress_config(&config,provider,&pool,"2001:db8::/64",&changed,&error) && changed);
    J *rows=config_sections(&config,"nikki","lan_access_control"),*row=json_object_array_get_idx(rows,0);
    CHECK(field_eq(row,".name","lansyra_vpn") && field_eq(row,"label","preserve me") && !member(row,"mac"));
    CHECK(str_eq(string_value(json_object_array_get_idx(member(row,"ip"),0)),"198.51.100.0/24"));
    CHECK(str_eq(string_value(json_object_array_get_idx(member(row,"ip6"),0)),"2001:db8::/64"));
    CHECK(field_eq(json_object_array_get_idx(rows,1),"enabled","1")); json_object_put(rows);
    CHECK(proxy_ingress_config(&config,provider,&pool,"2001:db8::/64",&changed,&error) && !changed);
    CHECK(proxy_ingress_config(&config,provider,&pool,"",&changed,&error) && changed);
    CHECK(!config_get(&config,"nikki","lansyra_vpn","ip6",NULL));
    CHECK(str_eq(config_get(&config,"nikki","proxy","tcp_mode",NULL),"tproxy"));
    CHECK(config_string(&config,"nikki","lansyra_vpn",NULL,"foreign",&error));
    CHECK(!proxy_ingress_config(&config,provider,&pool,"",&changed,&error) && str_eq(error.code,"guard_section_conflict"));
    config_close(&config);
}
int main(void) {
    ingress();
    Error error={0}; Config config={0}; CHECK(config_open(&config,&error));
    load(&config,"openclash","config main config\n option enable 0\n");
    load(&config,"nikki","config main config\n option enabled 1\nconfig proxy proxy\n option tcp_mode redirect\n option udp_mode tproxy\n");
    load(&config,"momo","config main config\n option enabled 0\n");
    char root[]="/tmp/lansyra-proxy-test-XXXXXX"; CHECK(mkdtemp(root));
    table(root,"tcp","header\n 0: 0100007F:0035 00000000:0000 0A 00:00\n 1: 0100007F:14E9 00000000:0000 01 00:00\n");
    table(root,"tcp6","header\n 0: 00000000000000000000000000000000:04D2 00000000000000000000000000000000:0000 0A 00:00\n");
    table(root,"udp","header\n 0: 0100007F:14E9 00000000:0000 07 00:00\n");
    Fixture f={.managed=true}; ProxyProbe probe={.context=&f,.installed=installed,.service_list=service_list,.command=command,.proc_net=root};
    J *settings=json_object_new_object();
    J *result=proxy_diagnostics(&config,settings,&probe,&error);
    CHECK(result && !error.code && f.services==1 && f.commands==4);
    CHECK(field_eq(result,"label","Nikki") && flag(result,"running") && flag(result,"ingress_ready") && flag(result,"supported"));
    J *targets=member(result,"targets"),*dns=member(targets,"lan_dns_hijack"),*ports=member(dns,"ports");
    CHECK(flag(dns,"available") && json_object_array_length(ports)==2);
    J *first=json_object_array_get_idx(ports,0),*second=json_object_array_get_idx(ports,1);
    CHECK(json_object_get_int(member(first,"port"))==53 && flag(first,"tcp") && !member(first,"udp"));
    CHECK(json_object_get_int(member(second,"port"))==5353 && member(second,"tcp") && !flag(second,"tcp") && flag(second,"udp"));
    J *row=json_object_array_get_idx(member(member(targets,"lan_tproxy"),"ports"),0);
    CHECK(flag(row,"tcp") && !member(row,"udp"));
    json_object_put(result);

    f.no_ingress=true; f.no_tproxy=true;
    CHECK(config_string(&config,"nikki","proxy","tcp_mode","tun",&error));
    result=proxy_diagnostics(&config,settings,&probe,&error);
    CHECK(result && !flag(result,"ingress_ready") && !member(member(result,"targets"),"lan_redirect"));
    J *tproxy=member(member(result,"targets"),"lan_tproxy"),*tun=member(result,"tun");
    CHECK(tproxy && !flag(tproxy,"available") && json_object_array_length(member(tproxy,"ports"))==0);
    CHECK(field_eq(tun,"device","tun0") && flag(tun,"rule") && json_object_get_int(member(tun,"table"))==81);
    json_object_put(result);
    f.invalid_route=true; f.unknown_rule=true;
    result=proxy_diagnostics(&config,settings,&probe,&error); tun=member(result,"tun");
    CHECK(tun && !member(tun,"device") && !member(tun,"rule")); json_object_put(result);

    CHECK(!proxy_detect_live(&config,&probe,&error) && str_eq(error.code,"guard_requires_proxy")); error.code=NULL;
    f.managed_installed=true;
    CHECK(proxy_detect_live(&config,&probe,&error)==proxy_provider("nikki"));
    CHECK(config_string(&config,"nikki","config","core_only","1",&error));
    CHECK(!proxy_detect_live(&config,&probe,&error) && str_eq(error.code,"guard_proxy_mode")); error.code=NULL;

    f.managed=false; f.commands=0;
    result=proxy_diagnostics(&config,settings,&probe,&error);
    CHECK(result && !flag(result,"running") && flag(result,"supported") && f.commands==0); json_object_put(result);
    f.external=true;
    result=proxy_diagnostics(&config,settings,&probe,&error);
    CHECK(!result && str_eq(error.code,"guard_proxy_conflict")); error.code=NULL;
    CHECK(config_string(&config,"nikki","config","enabled","0",&error));
    result=proxy_diagnostics(&config,settings,&probe,&error);
    CHECK(result && field_eq(result,"proxy","passwall") && flag(result,"running") && !flag(result,"supported") && f.commands==0);
    json_object_put(result);
    CHECK(!proxy_detect_live(&config,&probe,&error) && str_eq(error.code,"guard_proxy_unsupported")); error.code=NULL;
    f.external=false;
    result=proxy_diagnostics(&config,settings,&probe,&error);
    CHECK(!result && str_eq(error.code,"guard_requires_proxy")); error.code=NULL;
    put_string(settings,"account_policy","1"); put_string(settings,"proxy_mode","gateway");
    put_string(settings,"proxy_gateway","192.0.2.1"); put_string(settings,"proxy_dns","192.0.2.53");
    f.services=f.commands=0;
    result=proxy_diagnostics(&config,settings,&probe,&error);
    CHECK(result && field_eq(result,"mode","gateway") && field_eq(result,"gateway","192.0.2.1") && field_eq(result,"dns","192.0.2.53"));
    CHECK(f.services==0 && f.commands==0); json_object_put(result);

    table(root,"tcp",NULL); table(root,"tcp6",NULL); table(root,"udp",NULL); CHECK(!rmdir(root));
    json_object_put(settings); config_close(&config); printf("%u native proxy diagnostic checks\n",checks); return 0;
}
