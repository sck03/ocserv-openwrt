/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "config.h"
#include <uci.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct uci_package *package_get(Config *config,const char *name) {
    struct uci_element *e;
    uci_foreach_element(&config->context->root,e) if(!strcmp(e->name,name)) return uci_to_package(e);
    return NULL;
}
static bool identifier(const char *text) {
    if(!text || !*text || strlen(text)>128) return false;
    for(const char *p=text;*p;p++) if(!((*p>='a'&&*p<='z')||(*p>='A'&&*p<='Z')||(*p>='0'&&*p<='9')||*p=='_')) return false;
    return true;
}
static bool lookup(Config *config,const char *package,const char *section,const char *key,struct uci_ptr *ptr,Error *error) {
    if(!identifier(package) || !identifier(section) || (key && !identifier(key))) return fail(error,"write_failed");
    memset(ptr,0,sizeof(*ptr)); ptr->package=package; ptr->section=section; ptr->option=key;
    ptr->p=package_get(config,package);
    if(!ptr->p) return fail(error,"unknown_schema");
    return !uci_lookup_ptr(config->context,ptr,NULL,false) || fail(error,"write_failed");
}
bool config_open(Config *config,Error *error) {
    config->context=uci_alloc_context();
    return config->context || fail(error,"internal_error");
}
void config_close(Config *config) { if(config->context) uci_free_context(config->context); config->context=NULL; }
bool config_import(Config *config,const char *package,const File *source,Error *error) {
    if(!source->exists) return true;
    if(!identifier(package) || memchr(source->data,0,source->length)) return fail(error,"unknown_schema");
    FILE *stream=fmemopen(source->data,source->length,"r"); if(!stream) return fail(error,"write_failed");
    bool ok=true;
    struct uci_package *old=package_get(config,package), *loaded=NULL;
    if(old) uci_unload(config->context,old);
    if(ok) ok=!uci_import(config->context,stream,package,&loaded,true);
    fclose(stream); return ok || fail(error,"unknown_schema");
}
bool config_load(Config *config,const char *package,Error *error) {
    if(package_get(config,package)) return true;
    Text path={0}; text_format(&path,"/etc/config/%s",package); File source={0};
    bool ok=identifier(package) && file_read(path.data,FILE_LIMIT,&source,error) && config_import(config,package,&source,error);
    text_free(&path); file_free(&source); return ok;
}
bool config_export(Config *config,const char *package,File *out,Error *error) {
    memset(out,0,sizeof(*out)); struct uci_package *p=package_get(config,package);
    if(!p) return fail(error,"write_failed");
    FILE *stream=open_memstream(&out->data,&out->length); if(!stream) return fail(error,"write_failed");
    bool ok=!uci_export(config->context,stream,p,false);
    if(fclose(stream)) ok=false;
    if(out->length>FILE_LIMIT) ok=false;
    if(!ok) { file_free(out); return fail(error,"write_failed"); }
    out->exists=true;
    return true;
}
static J *section_json(struct uci_section *section) {
    J *row=json_object_new_object(); put_string(row,".name",section->e.name); put_string(row,".type",section->type);
    struct uci_element *e;
    uci_foreach_element(&section->options,e) {
        struct uci_option *option=uci_to_option(e);
        if(option->type==UCI_TYPE_STRING) put_string(row,e->name,option->v.string);
        else {
            J *items=json_object_new_array(); struct uci_element *item;
            uci_foreach_element(&option->v.list,item) json_object_array_add(items,json_object_new_string(item->name));
            json_object_object_add(row,e->name,items);
        }
    }
    return row;
}
J *config_sections(Config *config,const char *package,const char *type) {
    J *rows=json_object_new_array(); struct uci_package *p=package_get(config,package); if(!p) return rows;
    struct uci_element *e;
    uci_foreach_element(&p->sections,e) { struct uci_section *s=uci_to_section(e); if(!type || !strcmp(s->type,type)) json_object_array_add(rows,section_json(s)); }
    return rows;
}
J *config_section(Config *config,const char *package,const char *section) {
    struct uci_ptr ptr; Error error={0};
    return lookup(config,package,section,NULL,&ptr,&error) && ptr.s ? section_json(ptr.s) : NULL;
}
bool config_anonymous(Config *config,const char *package,const char *section) {
    struct uci_ptr ptr; Error error={0};
    return lookup(config,package,section,NULL,&ptr,&error) && ptr.s && ptr.s->anonymous;
}
const char *config_get(Config *config,const char *package,const char *section,const char *key,const char *fallback) {
    struct uci_ptr ptr; Error error={0};
    if(!lookup(config,package,section,key,&ptr,&error)) return fallback;
    if(!key) return ptr.s ? ptr.s->type : fallback;
    return ptr.o && ptr.o->type==UCI_TYPE_STRING ? ptr.o->v.string : fallback;
}
bool config_delete(Config *config,const char *package,const char *section,const char *key,Error *error) {
    struct uci_ptr ptr; if(!lookup(config,package,section,key,&ptr,error)) return false;
    if(!ptr.s || (key && !ptr.o)) return true;
    return !uci_delete(config->context,&ptr) || fail(error,"write_failed");
}
bool config_string(Config *config,const char *package,const char *section,const char *key,const char *value,Error *error) {
    if(!value) return config_delete(config,package,section,key,error);
    struct uci_ptr ptr; if(!lookup(config,package,section,key,&ptr,error)) return false;
    ptr.value=value; return !uci_set(config->context,&ptr) || fail(error,"write_failed");
}
bool config_set(Config *config,const char *package,const char *section,const char *key,J *value,Error *error) {
    if(!value || json_object_is_type(value,json_type_boolean)) return config_delete(config,package,section,key,error);
    if(string_value(value)) return config_string(config,package,section,key,string_value(value),error);
    if(!array_limit(value,4096) || !key) return fail(error,"write_failed");
    if(!config_delete(config,package,section,key,error)) return false;
    for(size_t i=0;i<json_object_array_length(value);i++) {
        const char *item=string_value(json_object_array_get_idx(value,i)); struct uci_ptr ptr;
        if(!item || !lookup(config,package,section,key,&ptr,error)) return fail(error,"write_failed");
        ptr.value=item; if(uci_add_list(config->context,&ptr)) return fail(error,"write_failed");
    }
    return true;
}
bool config_add(Config *config,const char *package,const char *type,char **name,Error *error) {
    struct uci_package *p=package_get(config,package); struct uci_section *section=NULL;
    if(!p || uci_add_section(config->context,p,type,&section)) return fail(error,"write_failed");
    *name=copy_string(section->e.name); return true;
}
bool config_reorder(Config *config,const char *package,const char *section,unsigned index,Error *error) {
    struct uci_ptr ptr; if(!lookup(config,package,section,NULL,&ptr,error)) return false;
    return (ptr.s && !uci_reorder_section(config->context,ptr.s,index)) || fail(error,"write_failed");
}
bool config_replace(Config *config,const char *package,const char *section,J *value,Error *error) {
    if(!value) return config_delete(config,package,section,NULL,error);
    const char *type=string_value(member(value,".type")); if(!type) return fail(error,"write_failed");
    J *before=config_section(config,package,section);
    bool ok=config_string(config,package,section,NULL,type,error);
    if(before) {
        json_object_object_foreach(before,key,item) { (void)item; if(ok && key[0]!='.' && !member(value,key)) ok=config_delete(config,package,section,key,error); }
        json_object_put(before);
    }
    json_object_object_foreach(value,key,item) { if(ok && key[0]!='.') ok=config_set(config,package,section,key,item,error); }
    return ok;
}
bool config_pending(const char *package,Error *error) {
    if(!identifier(package)) return fail(error,"bad_request");
    Text path={0}; text_format(&path,"/tmp/.uci/%s",package); File source={0};
    bool ok=file_read(path.data,FILE_LIMIT,&source,error);
    if(ok && source.exists && source.length) ok=fail(error,"pending_changes");
    file_free(&source); text_free(&path); return ok;
}
