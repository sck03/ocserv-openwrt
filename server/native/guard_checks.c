/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _GNU_SOURCE
#include "guard_checks.h"
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef __linux__
#include <sched.h>
#include <sys/mount.h>
#endif

static bool stage_text(const File *file) {
    return file && file->exists && file->data && file->length<=FILE_LIMIT && !memchr(file->data,0,file->length);
}
static bool render(const GuardStage *stage,const File *template,char **conf,char **passwd,Error *error) {
    const File *source=guard_stage_candidate(stage,"/etc/config/ocserv"),*dhcp=guard_stage_candidate(stage,"/etc/config/dhcp");
    const File *local=guard_stage_candidate(stage,GUARD_LOCAL_FILE);
    if(!stage_text(source) || !stage_text(dhcp) || !stage_text(template) || !stage_text(local)) return fail(error,"config_check_failed");
    Config config={0}; J *settings=NULL,*dns=NULL,*routes=NULL,*users=NULL,*dnsmasq=NULL;
    bool ok=config_open(&config,error) && config_import(&config,"ocserv",source,error) && config_import(&config,"dhcp",dhcp,error);
    if(ok) {
        settings=config_section(&config,"ocserv","config"); dns=config_sections(&config,"ocserv","dns");
        routes=config_sections(&config,"ocserv","routes"); users=config_sections(&config,"ocserv","ocservusers");
        dnsmasq=config_sections(&config,"dhcp","dnsmasq");
        ok=(field_eq(settings,".type","ocserv") && json_object_array_length(dnsmasq)) || fail(error,"config_check_failed");
    }
    if(ok) {
        const char *domain=string_member(json_object_array_get_idx(dnsmasq,0),"domain","");
        *conf=render_runtime_config(template,local,settings,dns,routes,domain,error);
        ok=*conf && (standard_auth(*conf) || fail(error,"custom_auth_file"));
        if(ok) { *passwd=password_file(users,error); ok=*passwd!=NULL; }
    }
    json_object_put(settings); json_object_put(dns); json_object_put(routes); json_object_put(users); json_object_put(dnsmasq);
    config_close(&config); return ok;
}

typedef struct { const char *uci,*rules_dir; } Overlay;
static int firewall_in_namespace(void *context) {
#ifdef __linux__
    const Overlay *overlay=context;
    /* fw4 opens fixed paths. Do not expose candidate files to procd or to
     * unrelated processes. Never bind anything if mount isolation failed. */
    if(unshare(CLONE_NEWNS) || mount(NULL,"/",NULL,MS_REC|MS_PRIVATE,NULL) ||
       mount(overlay->uci,"/etc/config/firewall",NULL,MS_BIND,NULL) ||
       mount(overlay->rules_dir,GUARD_ROOT,NULL,MS_BIND,NULL)) return 126;
    char *const args[]={"/sbin/fw4","check",NULL};
    char *const env[]={"PATH=/usr/sbin:/usr/bin:/sbin:/bin","LC_ALL=C",NULL};
    execve(args[0],args,env);
#else
    (void)context;
#endif
    return 127;
}
static bool check_rules(const char *rules,const Overlay *overlay,const GuardChecks *runtime,Error *error) {
    const char *const args[]={"/usr/sbin/nft","-c","-f",rules,NULL};
    CommandOptions options={.timeout_ms=10000,.limit=COMMAND_LIMIT};
    RuntimeRunner *runner=runtime ? runtime->commands : NULL;
    int status;
    if(runner && runner->execute) {
        Text output={0}; status=runner->execute(args,options.timeout_ms,&output,runner->context); text_free(&output);
    } else status=command_run(args,&options,NULL);
    if(status) return fail(error,"guard_firewall_failed");
    Overlay worker=*overlay;
    status=runtime && runtime->firewall_check ? runtime->firewall_check(overlay->uci,overlay->rules_dir,runtime->context) :
        process_worker(firewall_in_namespace,&worker,&options,NULL);
    return !status || fail(error,"guard_firewall_failed");
}
bool guard_check_candidates(const GuardStage *stage,const File *template,const GuardChecks *runtime,Error *error) {
    const File *firewall=guard_stage_candidate(stage,"/etc/config/firewall"),*rules=guard_stage_candidate(stage,GUARD_RULE_FILE);
    if(!stage_text(firewall) || !stage_text(rules)) return fail(error,"guard_firewall_failed");
    char *conf=NULL,*passwd=NULL;
    bool ok=render(stage,template,&conf,&passwd,error);
    const char *root=runtime && runtime->scratch_root ? runtime->scratch_root : WORK_ROOT;
    Text scratch={0},vpn={0},uci={0},guard={0},nft={0}; bool scratch_made=false,guard_made=false;
    if(ok && private_directory(root,error)) {
        text_format(&scratch,"%s/guard-check-XXXXXX",root);
        scratch_made=mkdtemp(scratch.data)!=NULL;
        if(!scratch_made) fail(error,"write_failed");
    }
    if(scratch_made) {
        text_format(&vpn,"%s/vpn",scratch.data); text_format(&uci,"%s/firewall",scratch.data);
        text_format(&guard,"%s/guard",scratch.data); text_format(&nft,"%s/guard.nft",guard.data);
        guard_made=mkdir(guard.data,0700)==0;
        if(!guard_made) fail(error,"write_failed");
    }
    Overlay overlay={.uci=uci.data,.rules_dir=guard.data};
    ok=guard_made && runtime_check_at(conf,passwd,vpn.data,runtime ? runtime->commands : NULL,error) &&
        file_write(uci.data,firewall->data,firewall->length,FILE_LIMIT,error) &&
        file_write(nft.data,rules->data,rules->length,FILE_LIMIT,error) && check_rules(nft.data,&overlay,runtime,error);
    if(guard_made) {
        bool removed=file_remove(nft.data,true,error);
        if(rmdir(guard.data) || !removed) ok=fail(error,"write_failed");
    }
    if(scratch_made) {
        bool removed=file_remove(uci.data,true,error);
        if(rmdir(scratch.data) || !removed) ok=fail(error,"write_failed");
    }
    text_free(&nft); text_free(&guard); text_free(&uci); text_free(&vpn); text_free(&scratch);
    free(conf); free(passwd); return ok;
}
