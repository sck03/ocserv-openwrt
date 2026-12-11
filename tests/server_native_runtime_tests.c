/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "runtime.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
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
static void check_absent(const char *prefix) {
    const char *suffix[]={".conf",".passwd"};
    for(size_t i=0;i<2;i++) { Text path={0}; File file={0}; Error error={0}; text_format(&path,"%s%s",prefix,suffix[i]); CHECK(file_read(path.data,FILE_LIMIT,&file,&error) && !file.exists); file_free(&file); text_free(&path); }
}
int main(void) {
    char root[]="/tmp/lansyra-runtime-XXXXXX"; CHECK(mkdtemp(root));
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
