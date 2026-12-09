/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "session_store.h"
#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *invalid="access_state_invalid";
static bool valid_id(const char *id) {
    if(!id || !*id || strlen(id)>20) return false;
    for(const char *p=id;*p;p++) if(*p<'0' || *p>'9') return false;
    return true;
}
static bool record_valid(J *row) {
    uint64_t index;
    return valid_id(string_value(member(row,"id"))) && username_valid(string_value(member(row,"name"))) &&
        decimal(string_value(member(row,"index")),INT_MAX,&index) && index>0 && ipv4(string_value(member(row,"address")),NULL) &&
        (field_eq(row,"mode","direct") || field_eq(row,"mode","proxy"));
}
static char *location(SessionStore *store,const char *name) { Text path={0}; text_format(&path,"%s/%s",store->root,name); return text_take(&path); }
static bool read_entry(SessionStore *store,const char *name,size_t limit,File *file,Error *error) {
    char *path=location(store,name); bool ok=file_read(path,limit,file,error); free(path); return ok;
}
static bool write_entry(SessionStore *store,const char *name,const char *value,size_t limit,Error *error) {
    char *path=location(store,name); bool ok=value ? file_write(path,value,strlen(value),limit,error) : file_remove(path,true,error); free(path); return ok;
}
static void record_name(const char *id,char file[32]) { snprintf(file,32,"%s.session",id); }
static char *binding(J *row) {
    Text file={0}; text_format(&file,"binding-%s-%s-%s.owners",string_member(row,"mode",""),string_member(row,"index",""),string_member(row,"address","")); return text_take(&file);
}
static char *record_text(J *row) {
    Text text={0}; text_format(&text,"%s %s %s %s\n",string_member(row,"name",""),string_member(row,"index",""),string_member(row,"address",""),string_member(row,"mode","")); return text_take(&text);
}
J *sessions_get(SessionStore *store,const char *id,Error *error) {
    if(!valid_id(id)) { fail(error,invalid); return NULL; }
    File file={0}; char name[32]; record_name(id,name);
    if(!read_entry(store,name,512,&file,error) || !file.exists) { file_free(&file); return NULL; }
    char username[65],index[21],address[16],mode[7]; J *row=NULL;
    if(memchr(file.data,0,file.length) || sscanf(file.data,"%64s %20s %15s %6s",username,index,address,mode)!=4) goto failed;
    row=json_object_new_object(); put_string(row,"id",id); put_string(row,"name",username); put_string(row,"index",index); put_string(row,"address",address); put_string(row,"mode",mode);
    char *expected=record_text(row); bool valid=record_valid(row) && !strcmp(expected,file.data); free(expected);
    if(!valid) goto failed;
    file_free(&file); return row;
failed:
    file_free(&file); json_object_put(row); fail(error,invalid); return NULL;
}
static bool session_file(const char *name,char id[21]) {
    size_t length=strlen(name); if(length<=8 || strcmp(name+length-8,".session")) return false;
    size_t digits=length-8;
    for(size_t i=0;i<digits;i++) if(name[i]<'0' || name[i]>'9') return false;
    if(digits>20) { id[0]=0; return true; }
    memcpy(id,name,digits); id[digits]=0; return true;
}
static bool index_file(const char *name) {
    size_t length=strlen(name); if(length<16 || length>128 || strncmp(name,"binding-",8) || strcmp(name+length-7,".owners")) return false;
    for(const char *p=name;*p;p++) if(!((*p>='0'&&*p<='9')||(*p>='a'&&*p<='z')||(*p>='A'&&*p<='Z')||*p=='.'||*p=='-')) return false;
    return true;
}
J *sessions_all(SessionStore *store,Error *error) {
    DIR *directory=opendir(store->root); if(!directory) { fail(error,"read_failed"); return NULL; }
    J *rows=json_object_new_array(); struct dirent *entry; size_t visited=0; bool ok=true;
    errno=0;
    while((entry=readdir(directory))) {
        if(++visited>SESSION_LIMIT*4+32) { ok=fail(error,invalid); break; }
        char id[21]; if(session_file(entry->d_name,id)) {
            if(json_object_array_length(rows)>=SESSION_LIMIT) { ok=fail(error,invalid); break; }
            J *row=sessions_get(store,id,error); if(!row) { ok=fail(error,invalid); break; }
            json_object_array_add(rows,row);
        }
        errno=0;
    }
    if(errno) ok=fail(error,"read_failed");
    closedir(directory);
    if(!ok) { json_object_put(rows); rows=NULL; } return rows;
}
static J *owners(SessionStore *store,const char *name,Error *error) {
    File file={0}; if(!read_entry(store,name,SESSION_LIMIT*21,&file,error)) return NULL;
    J *ids=json_object_new_object(); size_t offset=0;
    if(!file.exists) return ids;
    if(!file.length || memchr(file.data,0,file.length)) goto failed;
    while(offset<file.length) {
        const char *end=memchr(file.data+offset,'\n',file.length-offset); if(!end) goto failed;
        size_t length=(size_t)(end-file.data)-offset; if(!length || length>20) goto failed;
        char id[21]; memcpy(id,file.data+offset,length); id[length]=0;
        if(!valid_id(id) || member(ids,id) || json_object_object_length(ids)>=SESSION_LIMIT) goto failed;
        put_bool(ids,id,true); offset+=length+1;
    }
    file_free(&file); return ids;
failed:
    file_free(&file); json_object_put(ids); fail(error,invalid); return NULL;
}
static int compare_id(const void *a,const void *b) { return strcmp(*(const char *const *)a,*(const char *const *)b); }
static bool owners_save(SessionStore *store,const char *name,J *ids,Error *error) {
    size_t count=(size_t)json_object_object_length(ids);
    if(!count) return write_entry(store,name,NULL,0,error);
    if(count>SESSION_LIMIT) return fail(error,invalid);
    const char **sorted=allocate(count,sizeof(*sorted)); size_t index=0;
    json_object_object_foreach(ids,id,value) { (void)value; sorted[index++]=id; }
    qsort(sorted,count,sizeof(*sorted),compare_id); Text output={0};
    for(size_t i=0;i<count;i++) text_format(&output,"%s\n",sorted[i]);
    free(sorted);
    bool ok=write_entry(store,name,output.data,SESSION_LIMIT*21,error); text_free(&output); return ok;
}
static bool finish(SessionStore *store,size_t count,Error *error) {
    char value[24]; snprintf(value,sizeof(value),"%zu\n",count);
    if(!write_entry(store,"session-count",value,sizeof(value),error) || !write_entry(store,"owners-dirty",NULL,0,error)) return false;
    store->count=count; return true;
}
static bool remove_entries(SessionStore *store,J *keep,bool sessions,Error *error) {
    DIR *directory=opendir(store->root); if(!directory) return fail(error,"read_failed");
    struct dirent *entry; bool ok=true; size_t visited=0; errno=0;
    while((entry=readdir(directory))) {
        if(++visited>SESSION_LIMIT*4+32) { ok=fail(error,invalid); break; }
        char id[21]; const char *name=entry->d_name;
        if((index_file(name) && !member(keep,name)) || (sessions && session_file(name,id))) {
            if(!write_entry(store,name,NULL,0,error)) { ok=false; break; }
        }
        errno=0;
    }
    if(errno) ok=fail(error,"read_failed");
    closedir(directory); return ok;
}
bool sessions_open(SessionStore *store,const char *root,Error *error) {
    *store=(SessionStore){.root=root}; if(!private_directory(root,error)) return false;
    File count={0},dirty={0};
    if(!read_entry(store,"session-count",16,&count,error) || !read_entry(store,"owners-dirty",16,&dirty,error)) { file_free(&count); file_free(&dirty); return false; }
    uint64_t number=0; bool valid=count.exists && count.length>1 && !memchr(count.data,0,count.length) && count.data[count.length-1]=='\n';
    if(valid) { count.data[count.length-1]=0; valid=decimal(count.data,SESSION_LIMIT,&number); }
    bool rebuild=!valid || dirty.exists; file_free(&count); file_free(&dirty);
    if(!rebuild) { store->count=(size_t)number; return true; }
    if(!write_entry(store,"owners-dirty","1\n",16,error)) return false;
    J *rows=sessions_all(store,error); if(!rows) return false;
    J *groups=json_object_new_object();
    for(size_t i=0;i<json_object_array_length(rows);i++) {
        J *row=json_object_array_get_idx(rows,i); char *name=binding(row); J *ids=member(groups,name);
        if(!ids) { ids=json_object_new_object(); json_object_object_add(groups,name,ids); }
        put_bool(ids,string_member(row,"id",""),true); free(name);
    }
    bool ok=remove_entries(store,groups,false,error);
    json_object_object_foreach(groups,name,ids) { if(ok) ok=owners_save(store,name,ids,error); }
    if(ok) ok=finish(store,json_object_array_length(rows),error);
    json_object_put(groups); json_object_put(rows); return ok;
}
bool sessions_add(SessionStore *store,J *row,Error *error) {
    if(!record_valid(row) || store->count>=SESSION_LIMIT) return fail(error,invalid);
    const char *id=string_member(row,"id",""); J *existing=sessions_get(store,id,error);
    if(existing || error->code) { json_object_put(existing); return fail(error,invalid); }
    char *name=binding(row); J *ids=owners(store,name,error); bool ok=ids!=NULL;
    if(ok && member(ids,id)) ok=fail(error,invalid);
    if(ok) {
        put_bool(ids,id,true); char filename[32]; record_name(id,filename); char *value=record_text(row);
        ok=write_entry(store,"owners-dirty","1\n",16,error) && write_entry(store,filename,value,512,error) && owners_save(store,name,ids,error) && finish(store,store->count+1,error);
        free(value);
    }
    free(name); json_object_put(ids); return ok;
}
bool sessions_remove(SessionStore *store,J *rows,BindingRevoker revoke,void *context,Error *error) {
    if(!array_limit(rows,SESSION_LIMIT) || json_object_array_length(rows)>store->count) return fail(error,invalid);
    if(!json_object_array_length(rows)) return true;
    J *groups=json_object_new_object(),*bindings=json_object_new_object(),*removed=json_object_new_array(),*seen=json_object_new_object(); bool ok=true;
    for(size_t i=0;ok && i<json_object_array_length(rows);i++) {
        J *row=json_object_array_get_idx(rows,i); const char *id=string_value(member(row,"id"));
        if(!record_valid(row) || member(seen,id)) { ok=fail(error,invalid); break; }
        put_bool(seen,id,true); J *actual=sessions_get(store,id,error); bool same=json_object_equal(actual,row); json_object_put(actual);
        if(!same) { ok=fail(error,invalid); break; }
        char *name=binding(row); J *ids=member(groups,name);
        if(!ids) { ids=owners(store,name,error); if(ids) { json_object_object_add(groups,name,ids); json_object_object_add(bindings,name,json_object_get(row)); } }
        if(!ids || !member(ids,id)) ok=fail(error,invalid); else json_object_object_del(ids,id);
        free(name);
    }
    json_object_object_foreach(groups,name,ids) { if(!json_object_object_length(ids)) json_object_array_add(removed,json_object_get(member(bindings,name))); }
    if(ok) ok=revoke(removed,context,error);
    if(ok) ok=write_entry(store,"owners-dirty","1\n",16,error);
    for(size_t i=0;ok && i<json_object_array_length(rows);i++) { char name[32]; record_name(string_member(json_object_array_get_idx(rows,i),"id",""),name); ok=write_entry(store,name,NULL,0,error); }
    json_object_object_foreach(groups,save_name,save_ids) { if(ok) ok=owners_save(store,save_name,save_ids,error); }
    if(ok) ok=finish(store,store->count-json_object_array_length(rows),error);
    json_object_put(groups); json_object_put(bindings); json_object_put(removed); json_object_put(seen); return ok;
}
bool sessions_clear(SessionStore *store,Error *error) {
    return write_entry(store,"owners-dirty","1\n",16,error) && remove_entries(store,NULL,true,error) && finish(store,0,error);
}
