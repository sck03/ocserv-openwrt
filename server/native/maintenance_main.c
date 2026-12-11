/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Dependency-free bootstrap and post-removal utility; never a network entry point. */
#define _POSIX_C_SOURCE 200809L
#include "paths.h"
#include "posix_io.h"
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static bool number(const char *text,unsigned max,unsigned *value) {
    unsigned out=0;
    if(!*text) return false;
    for(;*text;text++) {
        if(*text<'0' || *text>'9') return false;
        unsigned digit=(unsigned)(*text-'0');
        if(out>max/10 || (out==max/10 && digit>max%10)) return false;
        out=out*10+digit;
    }
    *value=out; return true;
}
static bool lock_exec(char *const argv[],Error *error) {
    int fd=lease_acquire(MANAGEMENT_LOCK,1,0,error);
    if(fd<0) return false;
    char owner[32]; snprintf(owner,sizeof(owner),"%ld",(long)getpid());
    /* The record lock follows exec, not fork. The shell retains this inode
     * throughout package operations; daemon children never inherit ownership. */
    if(!setenv("OCSERV_EASY_LOCK_OWNER",owner,1) && fcntl(fd,F_SETFD,0)==0) execv(argv[0],argv);
    lease_release(fd); return fail(error,"exec_failed");
}
static bool replace(const char *from,const char *to,const char *expected,Error *error) {
    File before={0},current={0},after={0};
    bool ok=file_read(expected,FILE_LIMIT,&before,error) && before.exists &&
        file_read(to,FILE_LIMIT,&current,error) && file_equal(&before,&current);
    if(!ok && !error->code) fail(error,"configuration_changed");
    if(ok) ok=file_read(from,FILE_LIMIT,&after,error) && after.exists;
    if(ok && !file_equal(&current,&after)) ok=file_write(to,after.data,after.length,FILE_LIMIT,error);
    file_free(&before); file_free(&current); file_free(&after);
    return ok || fail(error,"read_failed");
}
int main(int argc,char **argv) {
    if(argc==2 && !strcmp(argv[1],"--version")) { puts("lansyra-maintenance 1"); return 0; }
    if(geteuid()!=0) { fputs("forbidden\n",stderr); return 1; }
    umask(077);
    Error error={0}; unsigned value; bool ok=false;
    if(argc>=3 && !strcmp(argv[1],"lock") && argv[2][0]=='/') ok=lock_exec(argv+2,&error);
    else if(argc==3 && !strcmp(argv[1],"owns") && number(argv[2],INT_MAX,&value)) return lease_owned_by(MANAGEMENT_LOCK,(pid_t)value) ? 0 : 1;
    else if(argc>=4 && !strcmp(argv[1],"run") && number(argv[2],600,&value) && value && argv[3][0]=='/') {
        const CommandOptions options={.timeout_ms=value*1000}; Text output={0};
        int result=command_run((const char *const *)(argv+3),&options,&output);
        if(output.length && fwrite(output.data,1,output.length,stdout)!=output.length && !result) result=125;
        free(output.data); return result;
    } else if(argc==3 && !strcmp(argv[1],"running")) return procd_state(argv[2],command_run);
    else if(argc==5 && !strcmp(argv[1],"replace")) ok=replace(argv[2],argv[3],argv[4],&error);
    else { fputs("usage: lansyra-maintenance <lock|owns|run|running|replace> ...\n",stderr); return 2; }
    if(!ok) fprintf(stderr,"%s\n",error.code ? error.code : "maintenance_failed");
    return ok ? 0 : 1;
}
