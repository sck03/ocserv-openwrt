/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "system.h"
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <unistd.h>

static bool capture(Text *out,const char *data,size_t length) {
    if(!out) return true;
    if(length>SIZE_MAX-out->length-1) return false;
    size_t need=out->length+length+1;
    if(need>out->capacity) {
        size_t capacity=need>SIZE_MAX/2 ? need : need*2;
        char *next=realloc(out->data,capacity);
        if(!next) return false;
        out->data=next; out->capacity=capacity;
    }
    for(size_t i=0;i<length;i++) out->data[out->length+i]=data[i];
    out->length+=length; out->data[out->length]=0; return true;
}
int command_run(const char *const argv[],const CommandOptions *options,Text *output) {
    size_t limit=options && options->consume && options->limit ? options->limit : COMMAND_LIMIT;
    unsigned timeout=options && options->timeout_ms ? options->timeout_ms : 5000;
    int pipes[2]; if(!argv || !argv[0] || pipe(pipes)) return 127;
    if(fcntl(pipes[0],F_SETFD,FD_CLOEXEC)<0 || fcntl(pipes[1],F_SETFD,FD_CLOEXEC)<0 ||
       fcntl(pipes[0],F_SETFL,O_NONBLOCK)<0) { close(pipes[0]); close(pipes[1]); return 125; }
    pid_t pid=fork();
    if(pid<0) { close(pipes[0]); close(pipes[1]); return 127; }
    if(!pid) {
        if(setsid()<0) _exit(127);
        close(pipes[0]);
        int input=open("/dev/null",O_RDONLY);
        if(input<0 || dup2(input,STDIN_FILENO)<0 || dup2(pipes[1],STDOUT_FILENO)<0 || dup2(pipes[1],STDERR_FILENO)<0) _exit(127);
        if(input>STDERR_FILENO) close(input);
        if(pipes[1]>STDERR_FILENO) close(pipes[1]);
        execv(argv[0],(char *const *)argv); _exit(127);
    }
    close(pipes[1]);
    uint64_t start=monotonic_ms(); size_t size=0; int code=124;
    bool eof=false,reaped=false; struct pollfd watch={.fd=pipes[0],.events=POLLIN|POLLHUP|POLLERR};
    for(;;) {
        for(;;) {
            if(monotonic_ms()-start>=timeout) { code=124; goto cancel; }
            if(eof) break;
            char chunk[4096]; ssize_t count=read(pipes[0],chunk,sizeof(chunk));
            if(count==0) { eof=true; break; }
            if(count<0) {
                if(errno==EINTR) continue;
                if(errno==EAGAIN || errno==EWOULDBLOCK) break;
                code=125; goto cancel;
            }
            size_t remaining=limit-size, accepted=(size_t)count>remaining ? remaining : (size_t)count;
            if(!(options && options->consume) && !capture(output,chunk,accepted)) { code=125; goto cancel; }
            if((size_t)count>remaining) { code=124; goto cancel; }
            size+=(size_t)count;
            if(options && options->consume && !options->consume(chunk,(size_t)count,options->context)) { code=125; goto cancel; }
        }
        if(!reaped) {
            int status; pid_t child=waitpid(pid,&status,WNOHANG);
            if(child<0 && errno!=EINTR) { reaped=errno==ECHILD; code=125; goto cancel; }
            if(child==pid) { reaped=true; code=WIFEXITED(status) ? WEXITSTATUS(status) : 128; }
        }
        if(reaped && eof) { close(pipes[0]); return code; }
        uint64_t elapsed=monotonic_ms()-start;
        int wait=elapsed>=timeout ? 0 : (int)(timeout-elapsed>50 ? 50 : timeout-elapsed);
        /* A pipe at EOF is always ready. Poll no descriptors while waiting for exit. */
        if(poll(eof ? NULL : &watch,eof ? 0 : 1,wait)<0 && errno!=EINTR) { code=125; goto cancel; }
    }
cancel:
    kill(-pid,SIGKILL);
    if(!reaped) { kill(pid,SIGKILL); while(waitpid(pid,NULL,0)<0 && errno==EINTR) { } }
    close(pipes[0]); return code;
}
