/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "system.h"
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

uint64_t monotonic_ms(void) {
    struct timespec now;
    if(clock_gettime(CLOCK_MONOTONIC,&now)) return 0;
    return (uint64_t)now.tv_sec*1000+(uint64_t)now.tv_nsec/1000000;
}
void delay_ms(unsigned ms) {
    struct timespec delay={ms/1000,(long)(ms%1000)*1000000};
    while(nanosleep(&delay,&delay) && errno==EINTR) { }
}
int lease_acquire(const char *path,unsigned attempts,unsigned delay,Error *error) {
    char *parent=copy_string(path), *slash=strrchr(parent,'/');
    if(!slash || slash==parent) { free(parent); fail(error,"write_failed"); return -1; }
    *slash=0; bool ok=private_directory(parent,error); free(parent);
    if(!ok) return -1;
    int fd=open(path,O_WRONLY|O_CREAT|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK,0600);
    if(fd<0) { fail(error,"write_failed"); return -1; }
    struct stat st;
    if(fstat(fd,&st) || !S_ISREG(st.st_mode) || fchmod(fd,0600)) {
        close(fd); fail(error,"write_failed"); return -1;
    }
    struct flock lock={.l_type=F_WRLCK,.l_whence=SEEK_SET,.l_start=0,.l_len=0};
    for(unsigned attempt=0;attempt<(attempts ? attempts : 1);attempt++) {
        if(!fcntl(fd,F_SETLK,&lock)) return fd;
        if(errno!=EACCES && errno!=EAGAIN && errno!=EINTR) { close(fd); fail(error,"write_failed"); return -1; }
        if(attempt+1<attempts) delay_ms(delay);
    }
    close(fd); fail(error,"busy"); return -1;
}
void lease_release(int fd) { if(fd>=0) close(fd); }
