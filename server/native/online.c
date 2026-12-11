/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "backend.h"
#include "online.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define ONLINE_LIMIT ((size_t)8*1024*1024)
#define ONLINE_TTL 5
typedef struct { J *value; uint64_t time; unsigned char generation[16]; char version[33]; bool valid; } OnlineState;
static OnlineState state={0};
static char *cache_path(const OnlineCache *cache,const char *suffix) {
    Text path={0}; text_format(&path,"%s/query-online%s",cache->root,suffix); return text_take(&path);
}
static uint64_t cache_now(OnlineCache *cache) { return cache->clock ? cache->clock(cache->context) : monotonic_ms(); }
static bool generation_read(OnlineCache *cache,unsigned char generation[16],bool *exists) {
    char *path=cache_path(cache,".generation"); File file={0}; Error error={0};
    bool ok=file_read(path,32,&file,&error); free(path);
    if(!ok) { file_free(&file); return false; }
    *exists=file.exists;
    if(file.exists) {
        if(file.length!=32) { file_free(&file); return false; }
        for(size_t i=0;i<16;i++) {
            unsigned hi,lo; char a=file.data[i*2],b=file.data[i*2+1];
            if(a>='0'&&a<='9') hi=(unsigned)(a-'0'); else if(a>='a'&&a<='f') hi=(unsigned)(a-'a'+10); else { file_free(&file); return false; }
            if(b>='0'&&b<='9') lo=(unsigned)(b-'0'); else if(b>='a'&&b<='f') lo=(unsigned)(b-'a'+10); else { file_free(&file); return false; }
            generation[i]=(unsigned char)(hi*16+lo);
        }
    }
    file_free(&file); return true;
}
static void generation_hex(const unsigned char generation[16],char hex[33]) {
    static const char digits[]="0123456789abcdef";
    for(size_t i=0;i<16;i++) { hex[2*i]=digits[generation[i]>>4]; hex[2*i+1]=digits[generation[i]&15]; }
    hex[32]=0;
}
static bool generation_equal(const unsigned char a[16],const unsigned char b[16]) { return !memcmp(a,b,16); }
static bool ensure_generation(OnlineCache *cache,unsigned char generation[16]) {
    bool exists=false;
    if(generation_read(cache,generation,&exists) && exists) return true;
    Error error={0}; if(!private_directory(cache->root,&error)) return false;
    if(generation_read(cache,generation,&exists) && exists) return true;
    if(!random_bytes(generation,16,&error)) return false;
    char token[33]; generation_hex(generation,token); char *path=cache_path(cache,".generation");
    bool ok=file_write(path,token,32,32,&error); free(path); return ok;
}
static J *normalize_online(J *value) {
    J *rows=member(value,"online");
    if(!array_limit(rows,4096)) return NULL;
    J *out=json_object_new_object(); put_bool(out,"online_error",flag(value,"online_error"));
    json_object_object_add(out,"online",json_clone(rows)); return out;
}
static void fingerprint(J *value,char version[33]) {
    static const uint32_t seeds[4]={2166136261u,2246822519u,3266489917u,668265263u};
    static const uint32_t primes[4]={16777619u,3266489917u,668265263u,2246822519u};
    uint32_t hash[4]; memcpy(hash,seeds,sizeof(hash));
    const char *data=json_object_to_json_string_ext(value,JSON_C_TO_STRING_PLAIN); size_t length=strlen(data);
    for(size_t i=0;i<length;i++) for(size_t j=0;j<4;j++) hash[j]=(hash[j]^(unsigned char)data[i])*primes[j];
    for(size_t i=0;i<4;i++) snprintf(version+i*8,9,"%08x",hash[i]);
}
static bool version_valid(const char *version) {
    if(!version || strlen(version)!=32) return false;
    for(size_t i=0;i<32;i++) if(!((version[i]>='0'&&version[i]<='9') || (version[i]>='a'&&version[i]<='f'))) return false;
    return true;
}
static J *online_result(J *value,const char *version) {
    J *out=json_clone(value); put_string(out,"online_version",version);
    put_int(out,"online_count",(int64_t)json_object_array_length(member(out,"online"))); return out;
}
static bool cache_read(OnlineCache *cache,const unsigned char generation[16],uint64_t now,unsigned ttl,J **value,char version[33],uint64_t *time) {
    char *path=cache_path(cache,".json"); File file={0}; Error error={0};
    bool ok=file_read(path,ONLINE_LIMIT,&file,&error); free(path);
    if(!ok || !file.exists) { file_free(&file); return false; }
    J *entry=parse_json(file.data,file.length,false,&error); file_free(&file);
    J *raw_time=member(entry,"time"),*raw_generation=member(entry,"generation"),*raw_value=member(entry,"value");
    int64_t stamp=json_object_is_type(raw_time,json_type_int) ? json_object_get_int64(raw_time) : -1;
    bool valid=stamp>=0 && (uint64_t)stamp<=now && now-(uint64_t)stamp<(uint64_t)ttl*1000 &&
        json_object_is_type(raw_generation,json_type_string) && json_object_get_string_len(raw_generation)==32 &&
        array_limit(member(raw_value,"online"),4096);
    if(valid) {
        unsigned char decoded[16]; const char *hex=json_object_get_string(raw_generation);
        for(size_t i=0;i<16 && valid;i++) {
            unsigned hi,lo; char a=hex[i*2],b=hex[i*2+1];
            if(a>='0'&&a<='9') hi=(unsigned)(a-'0'); else if(a>='a'&&a<='f') hi=(unsigned)(a-'a'+10); else { valid=false; break; }
            if(b>='0'&&b<='9') lo=(unsigned)(b-'0'); else if(b>='a'&&b<='f') lo=(unsigned)(b-'a'+10); else { valid=false; break; }
            decoded[i]=(unsigned char)(hi*16+lo);
        }
        valid=valid && generation_equal(decoded,generation);
    }
    if(valid) {
        *value=json_clone(raw_value); *time=(uint64_t)stamp;
        const char *stored=string_value(member(entry,"version"));
        if(version_valid(stored)) memcpy(version,stored,33); else fingerprint(*value,version);
    }
    if(entry) json_object_put(entry);
    return valid;
}
static void cache_memory(OnlineCache *cache,J *value,const unsigned char generation[16],uint64_t time,const char *version) {
    if(strcmp(cache->root,"/var/run/ocserv-easy")) return;
    json_object_put(state.value); state.value=json_clone(value); state.time=time;
    memcpy(state.generation,generation,16); memcpy(state.version,version,33); state.valid=true;
}
static void cache_clear_memory(OnlineCache *cache) {
    if(strcmp(cache->root,"/var/run/ocserv-easy")) return;
    json_object_put(state.value); memset(&state,0,sizeof(state));
}
static void cache_remove_file(OnlineCache *cache,const char *suffix) { char *path=cache_path(cache,suffix); (void)unlink(path); free(path); }
bool online_cache_invalidate(OnlineCache *cache) {
    if(!cache || !cache->root) return false;
    cache_clear_memory(cache); cache_remove_file(cache,".json");
    Error error={0}; unsigned char raw[16]; char token[33];
    bool ok=private_directory(cache->root,&error) && random_bytes(raw,sizeof(raw),&error);
    if(ok) {
        generation_hex(raw,token); char *path=cache_path(cache,".generation");
        ok=file_write(path,token,32,32,&error); free(path);
    }
    if(!ok) cache_remove_file(cache,".generation");
    return ok;
}
J *online_cache_status(OnlineCache *cache,bool running,bool fresh,Error *error) {
    J *empty=json_object_new_object(); put_string(empty,"online_version",running?"uncached":"stopped");
    json_object_object_add(empty,"online",json_object_new_array()); put_int(empty,"online_count",0); put_bool(empty,"online_error",false);
    if(!running) return empty;
    if(!cache || !cache->root || !cache->query) { json_object_put(empty); fail(error,"internal_error"); return NULL; }
    unsigned ttl=cache->ttl_seconds ? cache->ttl_seconds : ONLINE_TTL; unsigned char generation[16];
    bool cacheable=ensure_generation(cache,generation); uint64_t now=cache_now(cache);
    J *value=NULL; char version[33]; uint64_t stamp=0;
    if(cacheable && !fresh && !strcmp(cache->root,"/var/run/ocserv-easy") && state.valid &&
        generation_equal(generation,state.generation) && now>=state.time && now-state.time<(uint64_t)ttl*1000) {
        value=json_clone(state.value); stamp=state.time; memcpy(version,state.version,33);
    } else if(cacheable && !fresh && cache_read(cache,generation,now,ttl,&value,version,&stamp)) {
        cache_memory(cache,value,generation,stamp,version);
    }
    if(value && !fresh) { J *result=online_result(value,version); json_object_put(value); json_object_put(empty); return result; }
    json_object_put(value); value=NULL;

    bool locked=false; int lock=-1;
    if(cacheable) {
        char *path=cache_path(cache,".lock"); Error lock_error={0};
        lock=lease_acquire(path,101,50,&lock_error); free(path); locked=lock>=0;
    }
    if(locked && !fresh) {
        bool current_cache=ensure_generation(cache,generation);
        bool hit=current_cache && cache_read(cache,generation,cache_now(cache),ttl,&value,version,&stamp);
        cacheable=current_cache;
        if(hit) { lease_release(lock); J *result=online_result(value,version); json_object_put(value); json_object_put(empty); return result; }
    } else if(fresh && locked) cacheable=online_cache_invalidate(cache) && ensure_generation(cache,generation);
    else if(!locked) cacheable=false;

    J *raw=cache->query(cache->context); value=normalize_online(raw); if(raw) json_object_put(raw);
    if(!value) {
        if(locked) lease_release(lock);
        json_object_put(empty); fail(error,"online_query_failed"); return NULL;
    }
    fingerprint(value,version); stamp=cache_now(cache);
    if(cacheable && locked) {
        unsigned char current[16];
        if(ensure_generation(cache,current) && generation_equal(generation,current)) {
            char *path=cache_path(cache,".json"); J *entry=json_object_new_object(); char hex[33]; generation_hex(generation,hex);
            put_int(entry,"time",(int64_t)stamp); put_string(entry,"generation",hex); put_string(entry,"version",version);
            json_object_object_add(entry,"value",json_clone(value)); Error ignored={0};
            if(file_json_write(path,entry,ONLINE_LIMIT,&ignored)) cache_memory(cache,value,generation,stamp,version);
            json_object_put(entry); free(path);
        }
    }
    if(locked) lease_release(lock);
    J *result=online_result(value,version); json_object_put(value); json_object_put(empty); return result;
}
static J *live_online(void *context) { (void)context; return occtl_online(); }
J *online_status(bool running,bool fresh,Error *error) {
    OnlineCache cache={.root="/var/run/ocserv-easy",.query=live_online,.ttl_seconds=ONLINE_TTL};
    return online_cache_status(&cache,running,fresh,error);
}
void online_invalidate(void) {
    OnlineCache cache={.root="/var/run/ocserv-easy"}; (void)online_cache_invalidate(&cache);
}
