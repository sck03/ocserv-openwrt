/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "maintenance_network.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#define CHECK(x) do { if(!(x)) { fprintf(stderr,"line %d: %s (%s)\n",__LINE__,#x,error.code ? error.code : "no error"); exit(1); } } while(0)
static Error error;
static const char *flags;
static int filter_status, lookup_status;
static int procd_fixture(const char *const args[],const CommandOptions *budget,Text *out) {
    CHECK(budget->limit<=32768 && budget->timeout_ms<=3000);
    const char *result;
    if(!strcmp(args[0],"/bin/ubus")) {
        CHECK(!strcmp(args[7],"{\"name\":\"ocserv\"}"));
        result="{\"ocserv\":{}}";
    } else {
        CHECK(!strcmp(args[0],"/usr/bin/jsonfilter") && !strcmp(args[4],"@['ocserv'].instances.*.running"));
        result=flags;
    }
    CHECK(out->data=strdup(result)); out->length=strlen(result);
    return !strcmp(args[0],"/bin/ubus") ? lookup_status : filter_status;
}
static void service_state(void) {
    flags="false\ntrue\n"; CHECK(procd_state("ocserv",procd_fixture)==PROCD_RUNNING);
    flags="false\n"; CHECK(procd_state("ocserv",procd_fixture)==PROCD_STOPPED);
    flags="true\nnull\n"; CHECK(procd_state("ocserv",procd_fixture)==PROCD_UNKNOWN);
    flags=""; filter_status=1; CHECK(procd_state("ocserv",procd_fixture)==PROCD_STOPPED);
    flags="diagnostic"; CHECK(procd_state("ocserv",procd_fixture)==PROCD_UNKNOWN);
    lookup_status=124; CHECK(procd_state("ocserv",procd_fixture)==PROCD_UNKNOWN);
    CHECK(procd_state("bad name",procd_fixture)==PROCD_UNKNOWN);
}
static const char *firewall="config defaults 'base'\n\toption flow_offloading '1'\nconfig rule 'external'\n\toption name 'Keep me'\n";
static File literal(const char *data) { return (File){.data=(char *)data,.length=strlen(data),.exists=true}; }
static void save(const char *dir,const char *name,const File *file) {
    char path[512]; snprintf(path,sizeof(path),"%s/%s",dir,name);
    CHECK(file_write(path,file->data,file->length,FILE_LIMIT,&error));
}
static File load(const char *dir,const char *name) {
    char path[512]; File file={0}; snprintf(path,sizeof(path),"%s/%s",dir,name);
    CHECK(file_read(path,FILE_LIMIT,&file,&error) && file.exists); return file;
}
static void lease(const char *dir) {
    char path[512]; snprintf(path,sizeof(path),"%s/lock",dir);
    int fd=lease_acquire(path,1,0,&error); CHECK(fd>=0);
    pid_t child=fork(); CHECK(child>=0);
    if(!child) {
        Error busy={0};
        _exit(lease_owned_by(path,getppid()) && lease_acquire(path,1,0,&busy)<0 && str_eq(busy.code,"busy") ? 0 : 1);
    }
    int status=0; CHECK(waitpid(child,&status,0)==child && WIFEXITED(status) && !WEXITSTATUS(status));
    lease_release(fd); CHECK(!lease_owned_by(path,child)); CHECK(unlink(path)==0);
}
int main(void) {
    char temp[]="/tmp/lansyra-maintenance-XXXXXX"; CHECK(mkdtemp(temp)); lease(temp); service_state();
    File config=literal("config ocserv 'config'\n\toption port '14443'\n\toption udp '1'\n\toption udp_port '14444'\nconfig dns\n\toption ip '1.1.1.1'\n"),fw=literal(firewall),candidate={0};
    CHECK(install_firewall_plan(&config,&fw,&candidate,&error));
    CHECK(strstr(candidate.data,"14443") && strstr(candidate.data,"14444") && strstr(candidate.data,"Keep me"));
    save(temp,"firewall",&candidate); save(temp,"ocserv",&config); file_free(&candidate);
    File clash=literal("config openclash 'config'\n\toption enable '0'\n\toption enable_redirect_dns '2'\n\tlist wan_ac_black_ips '192.168.1.0/24'\n\tlist lan_ac_black_ips '10.77.0.0/24'\n\tlist lan_ac_black_ips '172.16.0.0/24'\n"
        "config lansyra_access 'lansyra_accounts'\n\toption mode '0'\n\toption added '1'\n\toption home_added '1'\n\toption pool '10.77.0.0/24'\n\toption home '192.168.1.0/24'\n"
        "\toption dns_before 'value:1'\n\toption before_format '1'\n");
    save(temp,"openclash",&clash);
    File template=literal("const lan_inbound_device = [\"vpns*\"]; /* Lansyra VPN ingress */\n/* keep */\n");
    save(temp,"nikki-template",&template);
    CHECK(uninstall_network_stage(temp,&error));
    File result=load(temp,"firewall");
    CHECK(!strstr(result.data,"ocserv_vpn") && strstr(result.data,"Keep me")); file_free(&result);
    result=load(temp,"openclash");
    CHECK(!strstr(result.data,"lansyra_accounts") && !strstr(result.data,"10.77.0.0/24") && strstr(result.data,"172.16.0.0/24") && strstr(result.data,"enable_redirect_dns '1'")); file_free(&result);
    result=load(temp,"nikki-template");
    CHECK(!strcmp(result.data,"const lan_inbound_device = [];\n/* keep */\n")); file_free(&result);
    /* Never guess a saved DNS value when the marker has no format. */
    File untagged=clash;
    untagged.length=(size_t)(strstr(clash.data,"\toption before_format")-clash.data);
    save(temp,"openclash",&untagged);
    CHECK(!uninstall_network_stage(temp,&error) && str_eq(error.code,"access_proxy_acl_conflict"));
    error=(Error){0};
    result=load(temp,"openclash"); CHECK(file_equal(&result,&untagged)); file_free(&result);
    File collision=literal("config rule 'ocserv_vpn_entry'\n\toption name 'Unrelated rule'\n");
    CHECK(!install_firewall_plan(&config,&collision,&candidate,&error) && str_eq(error.code,"firewall_section_conflict"));
    error=(Error){0}; save(temp,"firewall",&collision);
    CHECK(!uninstall_network_stage(temp,&error) && str_eq(error.code,"firewall_section_conflict"));
    result=load(temp,"firewall"); CHECK(file_equal(&result,&collision)); file_free(&result);
    const char *names[]={"firewall","ocserv","openclash","nikki-template"};
    for(size_t i=0;i<sizeof(names)/sizeof(*names);i++) { char path[512]; snprintf(path,sizeof(path),"%s/%s",temp,names[i]); CHECK(unlink(path)==0); }
    CHECK(rmdir(temp)==0); return 0;
}
