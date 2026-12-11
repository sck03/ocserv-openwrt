/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "runtime.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static const char passwd_reference[]="/var/etc/ocpasswd";
static bool prefix_valid(const char *prefix) {
    if(!prefix || prefix[0]!='/' || strlen(prefix)>240) return false;
    const char *segment=prefix+1;
    for(const char *p=segment;;p++) {
        if(*p=='/' || !*p) {
            size_t length=(size_t)(p-segment);
            if(!length || (length==1 && segment[0]=='.') || (length==2 && segment[0]=='.' && segment[1]=='.')) return false;
            if(!*p) return true;
            segment=p+1; continue;
        }
        unsigned char c=(unsigned char)*p;
        if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='.'||c=='_'||c=='-')) return false;
    }
}
static bool remove_temp(const char *path,Error *error) {
    Error cleanup={0};
    if(file_remove(path,true,&cleanup)) return true;
    if(error) error->code="write_failed";
    return false;
}
bool runtime_check_at(const char *config,const char *passwd,const char *prefix,RuntimeRunner *runner,Error *error) {
    if(!config || !passwd || strlen(config)>FILE_LIMIT || strlen(passwd)>FILE_LIMIT || !prefix_valid(prefix)) return fail(error,"bad_request");
    Text config_path={0},passwd_path={0},candidate={0};
    text_format(&config_path,"%s.conf",prefix); text_format(&passwd_path,"%s.passwd",prefix);
    const char *cursor=config; size_t replacements=0;
    for(;;) {
        const char *match=strstr(cursor,passwd_reference);
        if(!match) { text_format(&candidate,"%s",cursor); break; }
        text_format(&candidate,"%.*s%s",(int)(match-cursor),cursor,passwd_path.data);
        cursor=match+sizeof(passwd_reference)-1; replacements++;
        if(candidate.length>FILE_LIMIT) break;
    }
    bool ok=true,attempted_passwd=false,attempted_config=false;
    if(!replacements) ok=fail(error,"custom_auth_file");
    if(ok && candidate.length>FILE_LIMIT) ok=fail(error,"file_too_large");
    if(ok) { attempted_passwd=true; ok=file_write(passwd_path.data,passwd,strlen(passwd),FILE_LIMIT,error); }
    if(ok) { attempted_config=true; ok=file_write(config_path.data,candidate.data,candidate.length,FILE_LIMIT,error); }
    int status=127;
    if(ok) {
        const char *args[]={"/usr/sbin/ocserv","--test-config","--config",config_path.data,NULL};
        Text output={0};
        if(runner && runner->execute) status=runner->execute(args,10000,&output,runner->context);
        else { CommandOptions options={.timeout_ms=10000,.limit=COMMAND_LIMIT}; status=command_run(args,&options,&output); }
        text_free(&output);
        if(status) ok=fail(error,"config_check_failed");
    }
    bool config_removed=!attempted_config || remove_temp(config_path.data,error);
    bool passwd_removed=!attempted_passwd || remove_temp(passwd_path.data,error);
    if(!config_removed || !passwd_removed) ok=false;
    text_free(&config_path); text_free(&passwd_path); text_free(&candidate); return ok;
}
bool runtime_check(const char *config,const char *passwd,Error *error) {
    return runtime_check_at(config,passwd,"/var/run/ocserv-easy/check",NULL,error);
}
static bool var_etc_ready(Error *error) {
    struct stat st;
    if(lstat("/var/etc",&st)) {
        if(errno!=ENOENT || mkdir("/var/etc",0755)) return fail(error,"write_failed");
        if(!file_sync_parent("/var/etc",error)) return false;
        if(lstat("/var/etc",&st)) return fail(error,"write_failed");
    }
    return S_ISDIR(st.st_mode) ? true : fail(error,"write_failed");
}
static bool snapshot_current(Snapshot *s,Error *error) {
    const char *paths[]={"/etc/config/ocserv","/etc/ocserv/ocserv.conf.template","/etc/ocserv/ocserv.conf.local"};
    const File *expected[]={&s->source,&s->template,&s->extra};
    for(size_t i=0;i<3;i++) {
        File current={0}; bool ok=file_read(paths[i],FILE_LIMIT,&current,error);
        if(ok && !file_equal(&current,expected[i])) ok=fail(error,"stale_revision");
        file_free(&current); if(!ok) return false;
    }
    return true;
}
static bool restore_file(const char *path,const File *before,const File *after,Error *error) {
    File current={0}; bool ok=file_read(path,FILE_LIMIT,&current,error);
    if(!ok) { file_free(&current); return false; }
    if(file_equal(&current,before)) { file_free(&current); return true; }
    if(!file_equal(&current,after)) { file_free(&current); return fail(error,"rollback_failed"); }
    file_free(&current);
    return before->exists ? file_write(path,before->data,before->length,FILE_LIMIT,error) : file_remove(path,true,error);
}
static bool publish_runtime(const char *config,const char *passwd,Error *error) {
    const char *paths[]={"/var/etc/ocpasswd","/var/etc/ocserv.conf"};
    File before[2]={{0}},after[2]={{0}};
    after[0]=(File){.data=(char *)passwd,.length=strlen(passwd),.exists=true};
    after[1]=(File){.data=(char *)config,.length=strlen(config),.exists=true};
    bool ok=true;
    for(size_t i=0;ok && i<2;i++) ok=file_read(paths[i],FILE_LIMIT,&before[i],error);
    bool have_before=ok;
    if(ok) ok=file_write(paths[0],after[0].data,after[0].length,FILE_LIMIT,error);
    if(ok) ok=file_write(paths[1],after[1].data,after[1].length,FILE_LIMIT,error);
    if(!ok && have_before) {
        Error rollback={0};
        bool restored=restore_file(paths[1],&before[1],&after[1],&rollback) && restore_file(paths[0],&before[0],&after[0],&rollback);
        if(!restored && error) error->code="rollback_failed";
    }
    file_free(&before[0]); file_free(&before[1]); return ok;
}
bool runtime_start(Error *error) {
    Snapshot snapshot={0}; char *config=NULL,*passwd=NULL; bool ok=snapshot_open(&snapshot,error);
    if(ok) { config=snapshot_render(&snapshot,error); ok=config!=NULL; }
    if(ok) { passwd=password_file(snapshot.users,error); ok=passwd!=NULL; }
    if(ok && !standard_auth(config)) ok=fail(error,"custom_auth_file");
    if(ok) ok=var_etc_ready(error) && private_directory("/var/etc/ocserv-stage",error);
    if(ok) ok=runtime_check_at(config,passwd,"/var/etc/ocserv-stage/check",NULL,error);
    if(ok) ok=snapshot_current(&snapshot,error);
    if(ok) ok=access_prepare(error);
    if(ok) ok=snapshot_current(&snapshot,error);
    if(ok) ok=publish_runtime(config,passwd,error);
    free(config); free(passwd); snapshot_close(&snapshot); return ok;
}
