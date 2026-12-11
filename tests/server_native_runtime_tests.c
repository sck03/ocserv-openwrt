/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "runtime.h"
#include "service.h"
#include "proxy_runtime.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static unsigned checks;
#define CHECK(x) do { checks++; if(!(x)) { fprintf(stderr,"check failed %s:%d: %s\n",__FILE__,__LINE__,#x); exit(1); } } while(0)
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
typedef struct { const char *expected; int result,calls; unsigned timeout; } ServiceFixture;
static int service_execute(const char *const args[],unsigned timeout,Text *output,void *context) {
    (void)output; ServiceFixture *f=context; f->calls++; f->timeout=timeout;
    CHECK(!strcmp(args[0],f->expected) && !strcmp(args[1],"restart") && !args[2]); return f->result;
}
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
    ServiceFixture fixture={.expected=expected.data}; runtime.execute=service_execute; runtime.context=&fixture;
    CHECK(service_command_at(&runtime,"ocserv",2,"restart",&error) && fixture.calls==1 && fixture.timeout==2000);
    CHECK(!service_command_at(&runtime,"../../attacker",2,"restart",&error) && str_eq(error.code,"bad_request") && fixture.calls==1); error.code=NULL;
    CHECK(!service_command_at(&runtime,"ocserv",2,"restart;id",&error) && str_eq(error.code,"bad_request") && fixture.calls==1); error.code=NULL;
    fixture.result=1; CHECK(!service_command_at(&runtime,"ocserv",2,"restart",&error) && str_eq(error.code,"service_failed") && fixture.calls==2); error.code=NULL;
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
static void check_absent(const char *prefix) {
    const char *suffix[]={".conf",".passwd"};
    for(size_t i=0;i<2;i++) { Text path={0}; File file={0}; Error error={0}; text_format(&path,"%s%s",prefix,suffix[i]); CHECK(file_read(path.data,FILE_LIMIT,&file,&error) && !file.exists); file_free(&file); text_free(&path); }
}
int main(void) {
    char root[]="/tmp/lansyra-runtime-XXXXXX"; CHECK(mkdtemp(root)); service_tests(root); proxy_tests();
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
