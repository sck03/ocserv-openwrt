/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "guard_checks.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define CHECK(x) do { if(!(x)) { fprintf(stderr,"check failed %s:%d: %s\n",__FILE__,__LINE__,#x); exit(1); } } while(0)
static char ocserv[]="config ocserv config\n option auth 'plain'\n option ipaddr '198.51.100.0'\n"
    "config dns lansyra_guard_dns\n option ip '198.51.100.1'\nconfig ocservusers alice\n option name 'alice'\n";
static char extra[]="route = default\n# isolated candidate local settings\n";
static char dhcp[]="config dnsmasq\n option domain 'test.invalid'\n";
static char firewall[]="config include lansyra_guard\n option path '" GUARD_RULE_FILE "'\n";
static char rules[]="table inet lansyra_guard {}\n";
static char template[]="auth = \"|AUTH|\"\n|ENABLE_DEFAULT_DOMAIN|default-domain = |DEFAULT_DOMAIN|\n";
#define CONTENT(s) { .data=(s), .length=sizeof(s)-1, .exists=true }
typedef struct { const char *root; int calls,fail_step; } Fixture;

static File read_fixture(Fixture *fixture,const char *path) {
    CHECK(!strncmp(path,fixture->root,strlen(fixture->root)) && path[strlen(fixture->root)]=='/');
    Error err={0}; File file={0}; CHECK(file_read(path,FILE_LIMIT,&file,&err) && file.exists); return file;
}
static int command(const char *const argv[],unsigned timeout,Text *output,void *context) {
    Fixture *f=context; f->calls++; CHECK(timeout==10000 && output!=NULL);
    if(f->calls==1) {
        CHECK(str_eq(argv[0],"/usr/sbin/ocserv") && str_eq(argv[1],"--test-config") && str_eq(argv[2],"--config") && !argv[4]);
        File config=read_fixture(f,argv[3]);
        const char *auth=strstr(config.data,"auth = \"plain[passwd="); CHECK(auth && !strstr(config.data,"/var/etc/ocpasswd"));
        CHECK(strstr(config.data,"default-domain = test.invalid") && strstr(config.data,"dns = 198.51.100.1") && strstr(config.data,extra));
        auth+=strlen("auth = \"plain[passwd="); const char *end=strchr(auth,']'); CHECK(end && end>auth);
        Text path={0}; text_format(&path,"%.*s",(int)(end-auth),auth);
        File passwords=read_fixture(f,path.data); CHECK(str_eq(passwords.data,"alice:*:!\n"));
        text_free(&path); file_free(&passwords); file_free(&config);
    } else {
        CHECK(f->calls==2 && str_eq(argv[0],"/usr/sbin/nft") && str_eq(argv[1],"-c") && str_eq(argv[2],"-f") && !argv[4]);
        File file=read_fixture(f,argv[3]); CHECK(str_eq(file.data,rules)); file_free(&file);
    }
    return f->calls==f->fail_step ? 1 : 0;
}
static int namespace_check(const char *uci,const char *guard,void *context) {
    Fixture *f=context; CHECK(++f->calls==3);
    File file=read_fixture(f,uci); CHECK(str_eq(file.data,firewall)); file_free(&file);
    Text path={0}; text_format(&path,"%s/guard.nft",guard);
    file=read_fixture(f,path.data); CHECK(str_eq(file.data,rules)); file_free(&file); text_free(&path);
    return f->fail_step==3 ? 126 : 0;
}
static void empty(const char *root) {
    DIR *d=opendir(root); CHECK(d); struct dirent *entry;
    while((entry=readdir(d))) CHECK(str_eq(entry->d_name,".") || str_eq(entry->d_name,".."));
    CHECK(!closedir(d));
}
int main(void) {
    char root[]="/tmp/lansyra-guard-checks-XXXXXX"; CHECK(mkdtemp(root));
    GuardStage stage={.valid=true,.count=5,.files={
        {.path="/etc/config/ocserv",.after=CONTENT(ocserv),.changed=true},
        {.path="/etc/config/dhcp",.before=CONTENT(dhcp)},
        {.path=GUARD_LOCAL_FILE,.after=CONTENT(extra),.changed=true},
        {.path="/etc/config/firewall",.after=CONTENT(firewall),.changed=true},
        {.path=GUARD_RULE_FILE,.after=CONTENT(rules),.changed=true}
    }};
    File source=CONTENT(template);
    Fixture f={.root=root}; RuntimeRunner runner={.execute=command,.context=&f};
    GuardChecks runtime={.scratch_root=root,.commands=&runner,.firewall_check=namespace_check,.context=&f};
    Error err={0}; CHECK(guard_check_candidates(&stage,&source,&runtime,&err) && f.calls==3); empty(root);
    for(int failure=1;failure<=3;failure++) {
        f.calls=0; f.fail_step=failure; err.code=NULL;
        CHECK(!guard_check_candidates(&stage,&source,&runtime,&err) && f.calls==failure);
        CHECK(str_eq(err.code,failure==1 ? "config_check_failed" : "guard_firewall_failed")); empty(root);
    }
    f.calls=0; err.code=NULL; stage.valid=false;
    CHECK(!guard_check_candidates(&stage,&source,&runtime,&err) && !f.calls); empty(root);
    CHECK(!rmdir(root)); puts("native Guard candidate checks passed"); return 0;
}
