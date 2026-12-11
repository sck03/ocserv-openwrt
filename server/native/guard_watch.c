/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "guard_watch.h"
#include "guard_log.h"
#include "guard_runtime.h"
#include "guard_state.h"
#include <errno.h>
#include <poll.h>
#include <sys/stat.h>
#include <syslog.h>
#include <unistd.h>
#ifdef __linux__
#include <sys/inotify.h>
#endif

#define TRANSACTION_ROOT "/etc/ocserv/easy-transaction"

bool guard_watch_running(void) {
    Error ignored={0}; J *params=json_object_new_object();
    put_string(params,"name","ocserv-easy-guard"); put_bool(params,"verbose",true);
    J *result=bus_call("service","list",params,3000,&ignored); json_object_put(params);
    J *instance=member(member(member(result,"ocserv-easy-guard"),"instances"),"native");
    J *argv=member(instance,"command");
    bool running=flag(instance,"running") && array_limit(argv,2) && json_object_array_length(argv)==2 &&
        str_eq(string_value(json_object_array_get_idx(argv,0)),"/usr/libexec/lansyra-backend") &&
        str_eq(string_value(json_object_array_get_idx(argv,1)),"guard-watch");
    json_object_put(result); return running;
}

#ifdef __linux__
static bool watch_path(int fd,const char *path,bool absent_ok,Error *error) {
    uint32_t mask=IN_CREATE|IN_MOVED_TO|IN_DELETE|IN_MOVED_FROM|IN_DELETE_SELF|IN_MOVE_SELF|IN_CLOSE_WRITE|IN_DONT_FOLLOW|IN_ONLYDIR;
    return inotify_add_watch(fd,path,mask)>=0 || (absent_ok && errno==ENOENT) || fail(error,"guard_worker_failed");
}
static bool unsettled(const char *path) {
    struct stat st;
    return !lstat(path,&st) || errno!=ENOENT;
}
static int wait_ms(void) {
    Error error={0}; J *state=NULL; int wait=60000;
    if(guard_state_load(GUARD_ROOT,&state,&error) && state && field_eq(state,"phase","pending")) {
        uint64_t now=monotonic_ms()/1000, deadline=json_object_get_uint64(member(state,"deadline"));
        uint64_t seconds=deadline>now ? deadline-now : 0;
        if(seconds<60) wait=seconds ? (int)seconds*1000 : 250;
    }
    json_object_put(state); return wait;
}
#endif
bool guard_watch(Error *error) {
#ifdef __linux__
    int fd=inotify_init1(IN_CLOEXEC|IN_NONBLOCK);
    if(fd<0) return fail(error,"guard_worker_failed");
    const char *last=NULL; uint64_t prune=0;
    for(;;) {
        if(!watch_path(fd,"/etc/ocserv",false,error) || !watch_path(fd,GUARD_ROOT,true,error) ||
           !watch_path(fd,TRANSACTION_ROOT,true,error)) break;
        Error step={0}; int wait=60000;
        if(unsettled(GUARD_STATE_FILE) || unsettled(TRANSACTION_ROOT "/state.json")) {
            if(guard_runtime_step(false,&step)) wait=wait_ms();
            else if(str_eq(step.code,"busy")) wait=250;
            else {
                if(!step.code) step.code="guard_worker_failed";
                if(!str_eq(step.code,last)) syslog(LOG_ERR,"ocserv-easy: native recovery requires attention: %s",guard_public_failure(step.code));
            }
        }
        last=step.code;
        uint64_t now=monotonic_ms();
        if(!prune || now>=prune) { guard_log_prune(); prune=now+60000; }
        struct pollfd p={.fd=fd,.events=POLLIN}; int rc=poll(&p,1,wait);
        if(rc<0 && errno==EINTR) continue;
        if(rc<0 || (rc>0 && !(p.revents&POLLIN))) { fail(error,"guard_worker_failed"); break; }
        if(rc>0) {
            /* Bounded drain; any remaining changes cause an immediate wake. */
            char events[8192]; ssize_t n=read(fd,events,sizeof(events));
            if(n<0 && errno!=EINTR && errno!=EAGAIN) { fail(error,"guard_worker_failed"); break; }
        }
    }
    close(fd);
#endif
    return fail(error,"guard_worker_failed");
}
