/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "system.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

void file_free(File *file) { free(file->data); memset(file,0,sizeof(*file)); }
bool file_equal(const File *a,const File *b) {
    return a->exists==b->exists && (!a->exists || (a->length==b->length && !memcmp(a->data,b->data,a->length)));
}
bool file_read(const char *path,size_t limit,File *out,Error *error) {
    memset(out,0,sizeof(*out));
    if(limit==SIZE_MAX) return fail(error,"file_too_large");
    int fd=open(path,O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK);
    if(fd<0) return errno==ENOENT || fail(error,"read_failed");
    struct stat st;
    if(fstat(fd,&st) || !S_ISREG(st.st_mode)) { close(fd); return fail(error,"read_failed"); }
    if(st.st_size<0 || (uintmax_t)st.st_size>limit) { close(fd); return fail(error,"file_too_large"); }
    size_t capacity=(size_t)st.st_size+1;
    if(capacity<4096) capacity=limit<4095 ? limit+1 : 4096;
    char *data=allocate(capacity,1); size_t length=0; bool ok=true;
    for(;;) {
        if(length==capacity) {
            size_t next=capacity>limit/2 ? limit+1 : capacity*2;
            if(next<=capacity) { ok=fail(error,"file_too_large"); break; }
            char *expanded=realloc(data,next);
            if(!expanded) { ok=fail(error,"internal_error"); break; }
            data=expanded; capacity=next;
        }
        ssize_t count=read(fd,data+length,capacity-length);
        if(count<0) { if(errno==EINTR) continue; ok=fail(error,"read_failed"); break; }
        if(!count) break;
        length+=(size_t)count;
        if(length>limit) { ok=fail(error,"file_too_large"); break; }
    }
    if(close(fd)) ok=fail(error,"read_failed");
    if(!ok) { free(data); return false; }
    data[length]=0; out->data=data; out->length=length; out->exists=true; return true;
}
bool file_sync_parent(const char *path,Error *error) {
    char *parent=copy_string(path), *slash=strrchr(parent,'/');
    if(slash==parent) slash[1]=0;
    else if(slash) *slash=0;
    else { free(parent); parent=copy_string("."); }
    int fd=open(parent,O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW); free(parent);
    if(fd<0) return fail(error,"write_failed");
    bool ok=fsync(fd)==0;
    if(close(fd)) ok=false;
    return ok || fail(error,"write_failed");
}
bool private_directory(const char *path,Error *error) {
    bool created=mkdir(path,0700)==0;
    if(!created && errno!=EEXIST) return fail(error,"write_failed");
    int fd=open(path,O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW);
    if(fd<0) return fail(error,"write_failed");
    struct stat st;
    bool ok=!fstat(fd,&st) && ((st.st_mode&0777)==0700 || !fchmod(fd,0700));
    if(close(fd)) ok=false;
    if(!ok) return fail(error,"write_failed");
    return !created || file_sync_parent(path,error);
}
bool random_bytes(void *data,size_t length,Error *error) {
    int fd=open("/dev/urandom",O_RDONLY|O_CLOEXEC); size_t offset=0;
    if(fd<0) return fail(error,"random_failed");
    while(offset<length) {
        ssize_t count=read(fd,(char *)data+offset,length-offset);
        if(count<0 && errno==EINTR) continue;
        if(count<=0) { close(fd); return fail(error,"random_failed"); }
        offset+=(size_t)count;
    }
    close(fd); return true;
}
bool random_hex(char *out,size_t bytes,Error *error) {
    unsigned char raw[64]; static const char hex[]="0123456789abcdef";
    if(bytes>sizeof(raw)) return fail(error,"random_failed");
    if(!random_bytes(raw,bytes,error)) return false;
    for(size_t i=0;i<bytes;i++) { out[i*2]=hex[raw[i]>>4]; out[i*2+1]=hex[raw[i]&15]; }
    out[bytes*2]=0; return true;
}
bool file_write(const char *path,const void *data,size_t length,size_t limit,Error *error) {
    if(length>limit || (!data && length)) return fail(error,"file_too_large");
    char nonce[33]; if(!random_hex(nonce,16,error)) return false;
    Text name={0}; text_format(&name,"%s.easy-%s",path,nonce);
    int fd=open(name.data,O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC|O_NOFOLLOW,0600);
    if(fd<0) { text_free(&name); return fail(error,"write_failed"); }
    size_t offset=0; bool ok=true;
    while(offset<length) {
        ssize_t count=write(fd,(const char *)data+offset,length-offset);
        if(count<0 && errno==EINTR) continue;
        if(count<=0) { ok=false; break; }
        offset+=(size_t)count;
    }
    if(ok && fsync(fd)) ok=false;
    if(close(fd)) ok=false;
    if(ok && rename(name.data,path)) ok=false;
    if(!ok) unlink(name.data);
    text_free(&name);
    if(!ok) return fail(error,"write_failed");
    return file_sync_parent(path,error);
}
bool file_keep(const char *path,const void *data,size_t length,size_t limit,Error *error) {
    File before={0}; if(!file_read(path,limit,&before,error)) return false;
    bool same=before.exists && before.length==length && (!length || !memcmp(before.data,data,length));
    file_free(&before); return same || file_write(path,data,length,limit,error);
}
bool file_remove(const char *path,bool missing_ok,Error *error) {
    if(unlink(path)) return (missing_ok && errno==ENOENT) || fail(error,"write_failed");
    return file_sync_parent(path,error);
}
bool file_json_write(const char *path,J *value,size_t limit,Error *error) {
    const char *data=json_object_to_json_string_ext(value,JSON_C_TO_STRING_PLAIN);
    return data ? file_write(path,data,strlen(data),limit,error) : fail(error,"internal_error");
}
J *file_json_read(const char *path,size_t limit,Error *error) {
    File source={0}; if(!file_read(path,limit,&source,error) || !source.exists) return NULL;
    J *result=parse_json(source.data,source.length,false,error); file_free(&source); return result;
}
