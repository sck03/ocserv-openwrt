/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "backend.h"
#include <stdlib.h>
#include <string.h>

static bool unchanged(const char *path,const File *before,Error *error) {
    File current={0}; bool ok=file_read(path,FILE_LIMIT,&current,error);
    if(ok && !file_equal(before,&current)) ok=fail(error,"stale_revision");
    file_free(&current); return ok;
}
bool snapshot_current(const Snapshot *s,Error *error) {
    return unchanged("/etc/config/ocserv",&s->source,error) && unchanged("/etc/config/firewall",&s->firewall,error) &&
        unchanged("/etc/ocserv/ocserv.conf.template",&s->template,error) && unchanged("/etc/ocserv/ocserv.conf.local",&s->extra,error);
}
bool snapshot_open(Snapshot *s,Error *error) {
    memset(s,0,sizeof(*s));
    s->journal=(Journal){.root="/etc/ocserv/easy-transaction",.resolve=transaction_path};
    if(!config_open(&s->uci,error) || !file_read("/etc/config/ocserv",FILE_LIMIT,&s->source,error) ||
       !file_read("/etc/config/firewall",FILE_LIMIT,&s->firewall,error) ||
       !file_read("/etc/ocserv/ocserv.conf.template",FILE_LIMIT,&s->template,error) ||
       !file_read("/etc/ocserv/ocserv.conf.local",FILE_LIMIT,&s->extra,error)) goto failed;
    if(!s->source.exists || !config_import(&s->uci,"ocserv",&s->source,error) ||
       !config_import(&s->uci,"firewall",&s->firewall,error)) goto failed;
    s->config=config_section(&s->uci,"ocserv","config");
    if(!field_eq(s->config,".type","ocserv")) { fail(error,"unknown_schema"); goto failed; }
    s->users=config_sections(&s->uci,"ocserv","ocservusers");
    s->dns=config_sections(&s->uci,"ocserv","dns"); s->routes=config_sections(&s->uci,"ocserv","routes");
    J *sets[]={s->users,s->dns,s->routes};
    for(size_t j=0;j<3;j++) for(size_t i=0;i<json_object_array_length(sets[j]);i++) {
        J *row=json_object_array_get_idx(sets[j],i); put_string(row,"id",string_member(row,".name",""));
        if(!j && !member(row,"access")) put_string(row,"access","direct");
        json_object_object_del(row,".name"); json_object_object_del(row,".type");
    }
    if(!snapshot_current(s,error)) goto failed;
    uint32_t hash[3]={1,7,0}; const File *files[]={&s->source,&s->firewall,&s->template,&s->extra};
    for(size_t i=0;i<4;i++) { if(i) revision_update(hash,"",1); revision_update(hash,files[i]->data,files[i]->length); }
    revision_text(hash,s->revision); return true;
failed:
    if(!error->code) fail(error,"unknown_schema");
    snapshot_close(s); return false;
}
void snapshot_close(Snapshot *s) {
    config_close(&s->uci); json_object_put(s->config); json_object_put(s->users); json_object_put(s->dns); json_object_put(s->routes);
    file_free(&s->source); file_free(&s->firewall); file_free(&s->template); file_free(&s->extra); journal_close(&s->journal); memset(s,0,sizeof(*s));
}
char *render_runtime_config(const File *template,const File *extra,J *section,J *dns,J *routes,const char *domain,Error *error) {
    J *input=settings_read(section,dns,routes), *validated=settings_validate(input,error); json_object_put(input);
    if(!validated) return NULL;
    J *config=json_clone(section), *settings=member(validated,"settings");
    json_object_object_foreach(settings,key,value) json_object_object_add(config,key,json_clone(value));
    char *result=config_render(template->exists ? template->data : "",extra->exists ? extra->data : "",config,
        member(validated,"dns"),member(validated,"routes"),domain,error);
    json_object_put(config); json_object_put(validated); return result;
}
char *snapshot_render(Snapshot *s,Error *error) {
    if(!config_load(&s->uci,"dhcp",error)) return NULL;
    J *rows=config_sections(&s->uci,"dhcp","dnsmasq");
    const char *domain=string_member(json_object_array_get_idx(rows,0),"domain","");
    char *out=render_runtime_config(&s->template,&s->extra,s->config,s->dns,s->routes,domain,error);
    json_object_put(rows); return out;
}
char *transaction_path(const char *name,void *context) {
    (void)context;
    static const char *paths[][2]={{"ocserv","/etc/config/ocserv"},{"firewall","/etc/config/firewall"},{"passwd","/var/etc/ocpasswd"},
        {"openclash","/etc/config/openclash"},{"nikki","/etc/config/nikki"},{"momo","/etc/config/momo"},
        {"nikki_template","/etc/nikki/ucode/hijack.ut"},{"momo_template","/etc/momo/ucode/hijack.ut"}};
    for(size_t i=0;i<sizeof(paths)/sizeof(paths[0]);i++) if(!strcmp(name,paths[i][0])) return copy_string(paths[i][1]);
    if(!strncmp(name,"user_",5) && username_valid(name+5)) { Text path={0}; text_format(&path,"%s/%s",USER_ROOT,name+5); return text_take(&path); }
    return NULL;
}
