/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "backend.h"
#include "transaction.h"
#include "proxy_runtime.h"
#include "service.h"
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static bool backup_directory(const char *path,Error *error) {
    bool created=mkdir(path,0755)==0;
    if(!created && errno!=EEXIST) return fail(error,"write_failed");
    int fd=open(path,O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW);
    if(fd<0) return fail(error,"write_failed");
    struct stat st; bool ok=!fstat(fd,&st) && S_ISDIR(st.st_mode);
    if(close(fd)) ok=false;
    if(!ok) return fail(error,"write_failed");
    return !created || file_sync_parent(path,error);
}
static bool backup_file(const char *root,const char *name,const File *file,bool empty_if_missing,Error *error) {
    if(!file->exists && !empty_if_missing) return true;
    Text path={0}; text_format(&path,"%s/%s",root,name);
    const char *data=file->exists ? file->data : ""; size_t length=file->exists ? file->length : 0;
    bool ok=file_keep(path.data,data,length,FILE_LIMIT,error); text_free(&path); return ok;
}
bool transaction_begin_at(Snapshot *snapshot,bool was_running,bool include_firewall,const char *backup_root,const char *passwd_path,Error *error) {
    if(!snapshot || !snapshot->journal.root || !snapshot->journal.resolve || snapshot->journal.state) return fail(error,"write_failed");
    if(include_firewall && !snapshot->firewall.exists) return fail(error,"firewall_unavailable");
    if(!backup_root || !backup_directory(backup_root,error) ||
       !backup_file(backup_root,"ocserv.uci",&snapshot->source,false,error) ||
       !backup_file(backup_root,"ocserv.conf.template",&snapshot->template,true,error) ||
       !backup_file(backup_root,"ocserv.conf.local",&snapshot->extra,true,error) ||
       (include_firewall && !backup_file(backup_root,"firewall.uci",&snapshot->firewall,false,error))) return false;
    if(passwd_path) {
        File passwd={0}; bool ok=file_read(passwd_path,FILE_LIMIT,&passwd,error) && backup_file(backup_root,"ocpasswd",&passwd,false,error);
        file_free(&passwd); if(!ok) return false;
    }
    return journal_begin(&snapshot->journal,was_running,error);
}
bool transaction_begin(Snapshot *snapshot,bool was_running,bool include_firewall,Error *error) {
    return transaction_begin_at(snapshot,was_running,include_firewall,"/etc/ocserv/easy-backup","/var/etc/ocpasswd",error);
}
bool transaction_begin_checked_at(Snapshot *snapshot,bool was_running,bool firewall,const char *backup_root,const char *passwd_path,Error *error) {
    bool ok=transaction_begin_at(snapshot,was_running,firewall,backup_root,passwd_path,error);
    if(!ok&&snapshot->journal.state) {
        const char *cause=error->code; Error rollback={0};
        if(!transaction_recover_journal(&snapshot->journal,false,NULL,&rollback)) error->code="rollback_failed";
        else error->code=cause;
    }
    return ok;
}
bool transaction_begin_checked(Snapshot *snapshot,bool was_running,bool firewall,Error *error) {
    return transaction_begin_checked_at(snapshot,was_running,firewall,"/etc/ocserv/easy-backup","/var/etc/ocpasswd",error);
}
static bool snapshot_file(Snapshot *snapshot,const char *name,File **file) {
    if(!strcmp(name,"ocserv")) { *file=&snapshot->source; return true; }
    if(!strcmp(name,"firewall")) { *file=&snapshot->firewall; return true; }
    return false;
}
static void file_assign(File *destination,const File *source) {
    File copy={.length=source->length,.exists=source->exists};
    if(source->exists) copy.data=copy_string(source->data);
    file_free(destination); *destination=copy;
}
bool transaction_commit_from(Snapshot *snapshot,const char *name,const File *before,const File *after,Error *error) {
    if(!snapshot || !snapshot->journal.state || !name || !before || !after) return fail(error,"write_failed");
    char *path=transaction_path(name,NULL); if(!path) return fail(error,"write_failed"); free(path);
    bool ok=journal_replace(&snapshot->journal,name,before,after,error);
    File *current=NULL;
    if(ok && snapshot_file(snapshot,name,&current)) file_assign(current,after);
    return ok;
}
bool transaction_commit(Snapshot *snapshot,const char *name,const File *after,Error *error) {
    if(!snapshot || !name || !after || !snapshot->journal.state) return fail(error,"write_failed");
    File *known=NULL; File loaded={0}; const File *before=NULL;
    if(snapshot_file(snapshot,name,&known)) before=known;
    else {
        char *path=transaction_path(name,NULL);
        if(!path) return fail(error,"write_failed");
        bool ok=file_read(path,FILE_LIMIT,&loaded,error); free(path);
        if(!ok) return false;
        before=&loaded;
    }
    bool ok=transaction_commit_from(snapshot,name,before,after,error);
    file_free(&loaded);
    return ok;
}
bool transaction_commit_config(Snapshot *snapshot,const char *package,const File *before,Error *error) {
    File after={0}; bool ok=config_export(&snapshot->uci,package,&after,error);
    if(ok) ok=transaction_commit_from(snapshot,package,before,&after,error);
    file_free(&after); return ok;
}
bool transaction_mark_service_at(Snapshot *snapshot,void (*invalidate)(void *),void *context,Error *error) {
    bool first=!flag(snapshot->journal.state,"service");
    if(!journal_mark(&snapshot->journal,"service",NULL,error)) return false;
    if(first) { if(invalidate) invalidate(context); else online_invalidate(); }
    return true;
}
bool transaction_mark_service(Snapshot *snapshot,Error *error) {
    return transaction_mark_service_at(snapshot,NULL,NULL,error);
}
static bool rollback_failed(Error *error) { if(error) error->code="rollback_failed"; return false; }
static bool command_step(const TransactionHooks *hooks,const char *service,unsigned timeout,const char *action,Error *error) {
    bool ok=hooks && hooks->service_command ? hooks->service_command(service,timeout,action,error,hooks->context) : service_command(service,timeout,action,error);
    return ok || rollback_failed(error);
}
static bool wait_step(const TransactionHooks *hooks,bool expected,Error *error) {
    bool ok=hooks && hooks->service_wait ? hooks->service_wait(expected,"rollback_failed",error,hooks->context) : service_wait(expected,"rollback_failed",error);
    return ok || rollback_failed(error);
}
static bool firewall_check(Error *error) {
    const char *args[]={"/sbin/fw4","check",NULL}; Text output={0};
    CommandOptions options={.timeout_ms=10000,.limit=COMMAND_LIMIT}; int status=command_run(args,&options,&output); text_free(&output);
    return status==0 || rollback_failed(error);
}
static bool proxy_enabled(const char *name) {
    const char *option=!strcmp(name,"openclash") ? "enable" : "enabled"; Config config={0}; Error error={0};
    bool ok=config_open(&config,&error) && config_load(&config,name,&error);
    bool enabled=ok && str_eq(config_get(&config,name,"config",option,""),"1"); config_close(&config); return enabled;
}
static bool proxy_wait(const TransactionHooks *hooks,const char *name,Error *error) {
    for(unsigned i=0;i<30;i++) {
        bool ready=hooks && hooks->proxy_ready ? hooks->proxy_ready(name,hooks->context) : proxy_ready(name,false);
        if(ready) return true;
        if(i<29) delay_ms(1000);
    }
    return rollback_failed(error);
}
bool transaction_recover_journal(Journal *journal,bool boot,const TransactionHooks *hooks,Error *error) {
    if(!journal || !journal_restore(journal,boot,error)) return rollback_failed(error);
    J *state=journal->state; if(!state) return true;
    bool service=flag(state,"service"),access=flag(state,"access"),firewall=flag(state,"firewall");
    const char *proxy=string_value(member(state,"proxy")); bool was_running=flag(state,"was_running");
    if(!boot) {
        if(service || access) {
            if(hooks && hooks->invalidate_online) hooks->invalidate_online(hooks->context);
            else online_invalidate();
        }
        if(access) {
            if(!command_step(hooks,"ocserv",15,"stop",error) || !wait_step(hooks,false,error)) return false;
            bool ok=hooks && hooks->access_prepare ? hooks->access_prepare(error,hooks->context) : access_prepare(error);
            if(!ok) return rollback_failed(error);
        }
        if(firewall) {
            bool checked=hooks && hooks->firewall_check ? hooks->firewall_check(error,hooks->context) : firewall_check(error);
            if(!checked || !command_step(hooks,"firewall",20,"reload",error)) return rollback_failed(error);
        }
        if(proxy) {
            if(!command_step(hooks,proxy,90,"restart",error)) return false;
            bool enabled=hooks && hooks->proxy_enabled ? hooks->proxy_enabled(proxy,hooks->context) : proxy_enabled(proxy);
            if(enabled && !proxy_wait(hooks,proxy,error)) return false;
        }
        if(service) {
            if(!command_step(hooks,"ocserv",15,was_running ? "restart" : "stop",error) || !wait_step(hooks,was_running,error)) return false;
        }
    }
    return journal_finish(journal,error) || rollback_failed(error);
}
bool transaction_abort_with_hooks(Snapshot *snapshot,const TransactionHooks *hooks,Error *error) {
    const char *cause=error->code ? error->code : "write_failed"; Error rollback={0};
    if(!transaction_recover_journal(&snapshot->journal,false,hooks,&rollback)) error->code="rollback_failed";
    else error->code=cause;
    return false;
}
bool transaction_abort(Snapshot *snapshot,Error *error) {
    return transaction_abort_with_hooks(snapshot,NULL,error);
}
bool transaction_finish_with_hooks(Snapshot *snapshot,const TransactionHooks *hooks,Error *error) {
    if(journal_finish(&snapshot->journal,error)) return true;
    return transaction_abort_with_hooks(snapshot,hooks,error);
}
bool transaction_finish(Snapshot *snapshot,Error *error) {
    return transaction_finish_with_hooks(snapshot,NULL,error);
}
bool transaction_recover(bool boot,Error *error) {
    Journal journal={.root="/etc/ocserv/easy-transaction",.resolve=transaction_path};
    bool ok=transaction_recover_journal(&journal,boot,NULL,error); journal_close(&journal); return ok;
}
