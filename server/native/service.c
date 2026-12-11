/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "service.h"
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

bool service_running_at(const ServiceRuntime *runtime) {
    const char *pid_path=runtime && runtime->pid_file ? runtime->pid_file : "/var/run/ocserv.pid";
    const char *proc_root=runtime && runtime->proc_root ? runtime->proc_root : "/proc";
    File file={0}; Error error={0}; if(!file_read(pid_path,64,&file,&error) || !file.exists) { file_free(&file); return false; }
    size_t start=0,end=0; while(start<file.length && (file.data[start]==' ' || file.data[start]=='\t' || file.data[start]=='\r' || file.data[start]=='\n')) start++;
    end=start; while(end<file.length && file.data[end]>='0' && file.data[end]<='9') end++;
    char number[32]; uint64_t value=0; bool valid=end>start && end-start<sizeof(number);
    if(valid) { memcpy(number,file.data+start,end-start); number[end-start]=0; valid=decimal(number,INT_MAX,&value) && value>1; }
    while(end<file.length && (file.data[end]==' ' || file.data[end]=='\t' || file.data[end]=='\r' || file.data[end]=='\n')) end++;
    valid=valid && end==file.length; file_free(&file); if(!valid) return false;
    Text path={0}; text_format(&path,"%s/%llu/exe",proc_root,(unsigned long long)value);
    char target[128]; ssize_t length=readlink(path.data,target,sizeof(target)-1); text_free(&path);
    if(length<0 || (size_t)length>=sizeof(target)-1) return false;
    target[length]=0; return !strcmp(target,"/usr/sbin/ocserv") || !strcmp(target,"/usr/sbin/ocserv (deleted)");
}
bool service_wait_at(ServiceRuntime *runtime,bool expected,unsigned attempts,unsigned delay,const char *code,Error *error) {
    if(!attempts || attempts>300 || delay>5000 || !plain_text(code,64) || !*code) return fail(error,"bad_request");
    for(unsigned i=0;i<attempts;i++) {
        if(service_running_at(runtime)==expected) return true;
        if(i+1<attempts) {
            if(runtime && runtime->pause) runtime->pause(delay,runtime->context);
            else delay_ms(delay);
        }
    }
    return fail(error,code);
}
static bool service_allowed(const char *service,const char *action) {
    if(!service || !action) return false;
    if(!strcmp(service,"ocserv")) return !strcmp(action,"start") || !strcmp(action,"stop") || !strcmp(action,"restart") ||
        !strcmp(action,"reload") || !strcmp(action,"initcerts") || !strcmp(action,"enabled");
    if(!strcmp(service,"firewall")) return !strcmp(action,"check") || !strcmp(action,"reload");
    if(!strcmp(service,"dnsmasq")) return !strcmp(action,"restart");
    if(!strcmp(service,"openclash") || !strcmp(service,"nikki") || !strcmp(service,"momo")) return !strcmp(action,"restart");
    if(!strcmp(service,"ocserv-easy-guard")) return !strcmp(action,"enable") || !strcmp(action,"restart");
    return false;
}
bool service_command_at(ServiceRuntime *runtime,const char *service,unsigned timeout,const char *action,Error *error) {
    if(!service_allowed(service,action) || !timeout || timeout>90) return fail(error,"bad_request");
    const char *directory=runtime && runtime->init_dir ? runtime->init_dir : "/etc/init.d";
    Text path={0}; text_format(&path,"%s/%s",directory,service); const char *args[]={path.data,action,NULL};
    Text output={0}; int status;
    if(runtime && runtime->execute) status=runtime->execute(args,timeout*1000,&output,runtime->context);
    else { CommandOptions options={.timeout_ms=timeout*1000,.limit=COMMAND_LIMIT}; status=command_run(args,&options,&output); }
    text_free(&output); text_free(&path);
    return status==0 || fail(error,"service_failed");
}
bool service_running(void) { return service_running_at(NULL); }
bool service_wait(bool expected,const char *code,Error *error) { return service_wait_at(NULL,expected,30,100,code,error); }
bool service_command(const char *service,unsigned timeout,const char *action,Error *error) {
    return service_command_at(NULL,service,timeout,action,error);
}
bool service_certificates(Error *error) { return service_command("ocserv",90,"initcerts",error); }
