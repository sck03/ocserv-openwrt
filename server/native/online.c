/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "backend.h"
#include "online.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define ONLINE_LIMIT ((size_t)8*1024*1024)
#define SUMMARY_LIMIT ((size_t)512)
#define ONLINE_TTL 5
#define DETAILS_FILE ".json"
#define SUMMARY_FILE ".summary.json"

static char *cache_path(const OnlineCache *cache,const char *suffix) {
    Text path={0}; text_format(&path,"%s/query-online%s",cache->root,suffix); return text_take(&path);
}
static uint64_t cache_now(OnlineCache *cache) { return cache->clock ? cache->clock(cache->context) : monotonic_ms(); }
static bool valid_hex(const char *token) { return token && strlen(token)==32 && strspn(token,"0123456789abcdef")==32; }
static bool generation_read(OnlineCache *cache,char token[33]) {
    char *path=cache_path(cache,".generation"); File file={0}; Error error={0};
    bool ok=file_read(path,32,&file,&error) && file.length==32 && valid_hex(file.data);
    if(ok) memcpy(token,file.data,33);
    free(path); file_free(&file); return ok;
}
static bool generation_write(OnlineCache *cache,char token[33]) {
    Error error={0};
    if(!private_directory(cache->root,&error) || !random_hex(token,16,&error)) return false;
    char *path=cache_path(cache,".generation"); bool ok=file_write(path,token,32,32,&error); free(path); return ok;
}
static bool ensure_generation(OnlineCache *cache,char token[33]) {
    return generation_read(cache,token) || generation_write(cache,token);
}
static void fingerprint(J *value,char version[33]) {
    static const uint32_t seeds[4]={2166136261u,2246822519u,3266489917u,668265263u};
    static const uint32_t primes[4]={16777619u,3266489917u,668265263u,2246822519u};
    uint32_t hash[4]; memcpy(hash,seeds,sizeof(hash));
    const char *data=json_object_to_json_string_ext(value,JSON_C_TO_STRING_PLAIN);
    for(;*data;data++) for(size_t j=0;j<4;j++) hash[j]=(hash[j]^(unsigned char)*data)*primes[j];
    for(size_t i=0;i<4;i++) snprintf(version+i*8,9,"%08x",hash[i]);
}
static J *summary(int64_t count,bool failed,const char *version) {
    J *out=json_object_new_object(); put_int(out,"online_count",count);
    put_bool(out,"online_error",failed); put_string(out,"online_version",version); return out;
}
static J *read_entry(OnlineCache *cache,const char *suffix,size_t limit) {
    char *path=cache_path(cache,suffix); Error ignored={0};
    J *entry=file_json_read(path,limit,&ignored); free(path); return entry;
}
static J *cache_read(OnlineCache *cache,const char *generation,OnlineView view) {
    // The small summary leases the matching immutable details for another TTL.
    J *entry=read_entry(cache,SUMMARY_FILE,SUMMARY_LIMIT);
    J *stamp=member(entry,"time"),*value=member(entry,"value"); uint64_t now=cache_now(cache);
    J *count=member(value,"online_count"),*rows=member(value,"online");
    int64_t n=json_object_get_int64(count);
    if(!json_object_is_type(stamp,json_type_int) || json_object_get_int64(stamp)<0 || json_object_get_uint64(stamp)>now ||
       now-json_object_get_uint64(stamp)>=ONLINE_TTL*1000 || !field_eq(entry,"generation",generation) ||
       !valid_hex(string_value(member(value,"online_version"))) || !json_object_is_type(count,json_type_int) ||
       n<0 || n>4096 || !json_object_is_type(member(value,"online_error"),json_type_boolean) ||
       rows!=NULL) value=NULL;
    if(value && view==ONLINE_DETAILS) {
        J *details=read_entry(cache,DETAILS_FILE,ONLINE_LIMIT),*list=member(details,"online");
        if(!field_eq(details,"generation",generation) || !field_eq(details,"online_version",string_value(member(value,"online_version"))) ||
           !array_limit(list,4096) || json_object_array_length(list)!=(size_t)n) value=NULL;
        else json_object_object_add(value,"online",json_object_get(list));
        json_object_put(details);
    }
    char current[33];
    if(value && (!generation_read(cache,current) || strcmp(generation,current))) value=NULL;
    json_object_get(value); json_object_put(entry); return value;
}
static void cache_write(OnlineCache *cache,const char *generation,J *value,J *rows,OnlineView view) {
    char current[33];
    if(!generation_read(cache,current) || strcmp(generation,current)) return;
    J *prior=view==ONLINE_SUMMARY ? read_entry(cache,SUMMARY_FILE,SUMMARY_LIMIT) : NULL;
    bool reuse=field_eq(prior,"generation",generation) && json_object_equal(member(prior,"value"),value);
    json_object_put(prior);
    Error ignored={0};
    if(!reuse) {
        J *details=json_object_new_object(); put_string(details,"generation",generation);
        put_string(details,"online_version",string_value(member(value,"online_version")));
        json_object_object_add(details,"online",json_object_get(rows));
        char *path=cache_path(cache,DETAILS_FILE);
        (void)file_json_write(path,details,ONLINE_LIMIT,&ignored); free(path); json_object_put(details);
    }
    J *entry=json_object_new_object(); put_int(entry,"time",(int64_t)cache_now(cache)); put_string(entry,"generation",generation);
    json_object_object_add(entry,"value",json_object_get(value));
    ignored.code=NULL; char *path=cache_path(cache,SUMMARY_FILE);
    (void)file_json_write(path,entry,SUMMARY_LIMIT,&ignored); free(path);
    json_object_put(entry);
}
static void cache_remove(OnlineCache *cache,const char *suffix) {
    char *path=cache_path(cache,suffix); (void)unlink(path); free(path);
}
bool online_cache_invalidate(OnlineCache *cache) {
    if(!cache || !cache->root) return false;
    char token[33]; bool ok=generation_write(cache,token);
    if(!ok) cache_remove(cache,".generation");
    cache_remove(cache,SUMMARY_FILE); cache_remove(cache,DETAILS_FILE);
    return ok;
}
J *online_cache_status(OnlineCache *cache,bool running,OnlineView view,Error *error) {
    if(!running) {
        J *out=summary(0,false,"stopped");
        if(view==ONLINE_DETAILS) json_object_object_add(out,"online",json_object_new_array());
        return out;
    }
    if(!cache || !cache->root || !cache->query) { fail(error,"internal_error"); return NULL; }
    char generation[33]; bool cacheable=ensure_generation(cache,generation);
    J *result=cacheable ? cache_read(cache,generation,view) : NULL;
    if(result) return result;

    int lock=-1;
    if(cacheable) {
        char *path=cache_path(cache,".lock"); Error ignored={0};
        lock=lease_acquire(path,101,50,&ignored); free(path);
    }
    if(lock>=0) {
        cacheable=ensure_generation(cache,generation);
        if(cacheable) result=cache_read(cache,generation,view);
    } else cacheable=false;

    if(!result) {
        J *value=cache->query(cache->context),*rows=member(value,"online");
        if(array_limit(rows,4096)) {
            char version[33]; fingerprint(value,version);
            result=summary((int64_t)json_object_array_length(rows),flag(value,"online_error"),version);
            if(cacheable) cache_write(cache,generation,result,rows,view);
            if(view==ONLINE_DETAILS) json_object_object_add(result,"online",json_object_get(rows));
        } else fail(error,"online_query_failed");
        json_object_put(value);
    }
    if(lock>=0) lease_release(lock);
    return result;
}
static J *live_online(void *context) { (void)context; return occtl_online(); }
J *online_status(bool running,OnlineView view,Error *error) {
    OnlineCache cache={.root=WORK_ROOT,.query=live_online};
    return online_cache_status(&cache,running,view,error);
}
void online_invalidate(void) {
    OnlineCache cache={.root=WORK_ROOT}; (void)online_cache_invalidate(&cache);
}
