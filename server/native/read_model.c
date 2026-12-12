/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "read_model.h"
#include "guard_log.h"
#include "guard_watch.h"
#include "guard_preflight.h"
#include "guard_state.h"
#include "maintenance_network.h"
#include "network_config.h"
#include "profile.h"
#include "proxy_runtime.h"
#include "service.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static bool white(char ch) { return ch==' ' || ch=='\t' || ch=='\r' || ch=='\n' || ch=='\f' || ch=='\v'; }
static bool record_pending(const char *path) {
    struct stat st;
    return !lstat(path,&st) || errno!=ENOENT;
}
static bool recovery_pending(void) {
    return record_pending(TRANSACTION_ROOT "/state.json") || record_pending(UPGRADE_PENDING) || record_pending(UNINSTALL_PENDING);
}
static bool settings_supported(Snapshot *s) {
    return (!member(s->config,"auth") || field_eq(s->config,"auth","plain")) && !field_eq(s->config,"proxy_arp","1");
}
const char *mptcp_policy(const char *raw,size_t length) {
    if(!raw) return "unavailable";
    size_t first=0; while(first<length && white(raw[first])) first++;
    while(length>first && white(raw[length-1])) length--;
    if(length-first!=1) return "unavailable";
    return raw[first]=='1' ? "enabled" : raw[first]=='0' ? "disabled" : "unavailable";
}

/* apk installed is authoritative. Bound the scan and never keep the full
 * package database or accept a truncated package record. */
bool read_package_version(const char *path,char version[65]) {
    const size_t limit=4u*1024u*1024u;
    int fd=open(path,O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK); if(fd<0) return false;
    struct stat st;
    if(fstat(fd,&st) || !S_ISREG(st.st_mode) || st.st_size<0 || (uintmax_t)st.st_size>limit) { close(fd); return false; }
    FILE *stream=fdopen(fd,"r"); if(!stream) { close(fd); return false; }
    static const char package[]="P:luci-app-ocserv-easy",characters[]="abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.+-_";
    char line[67]; size_t total=0,length=0; bool selected=false,found=false;
    while(total<=limit) {
        int ch=fgetc(stream);
        if(ch==EOF || ch=='\n') {
            if(ferror(stream)) break;
            if(!length) selected=false;
            else if(length>=2 && !memcmp(line,"P:",2)) selected=length==sizeof(package)-1 && !memcmp(line,package,length);
            else if(selected && length>=2 && !memcmp(line,"V:",2)) {
                if(ch=='\n' && length>2 && length<sizeof(line)) {
                    line[length]=0;
                    if(strspn(line+2,characters)==length-2) { memcpy(version,line+2,length-1); found=true; }
                }
                break;
            }
            if(ch==EOF) break;
            length=0;
        } else if(length<sizeof(line)) line[length++]=(char)ch;
        total++;
    }
    return fclose(stream)==0 && found;
}

J *project_configuration(Snapshot *s,const BackendPermissions *permissions,const ReadCapabilities *observed) {
    J *out=json_object_new_object(),*access=json_object_new_object(),*capabilities=json_object_new_object(),
        *settings=settings_read(s->config,s->dns,s->routes),*transport=json_object_new_object(),*profile=json_object_new_object();
    bool write=permissions && permissions->write, all_settings=write && permissions->settings;
    put_bool(access,"write",write); put_bool(access,"settings",all_settings); put_bool(access,"guard",all_settings && permissions->guard);
    json_object_object_add(out,"permissions",access);
    const char *version=observed->version ? observed->version : "unknown";
    put_string(out,"version",version); put_bool(out,"supported",service_version_supported(version));
    put_string(out,"ui_version",observed->ui_version ? observed->ui_version : "unknown");
    put_int(out,"api_version",API_VERSION); put_string(out,"revision",s->revision);
    put_bool(capabilities,"terminate",observed->terminate); json_object_object_add(out,"capabilities",capabilities);
    put_bool(out,"firewall_sync",s->firewall.exists);
    json_object_object_add(out,"users",public_users(s->users)); json_object_object_add(out,"settings",settings);
    Error capacity_error={0}; J *capacity=capacity_describe(settings,&capacity_error);
    json_object_object_add(out,"capacity",capacity ? capacity : json_object_new_boolean(false));
    json_object_object_add(out,"offloading",offloading_status(&s->uci,field_eq(settings,"account_policy","1")));
    put_string(transport,"mptcp_kernel",observed->mptcp); json_object_object_add(out,"transport",transport);
    put_bool(out,"settings_supported",settings_supported(s));
    put_bool(out,"autostart",observed->autostart); put_bool(out,"installation_pending",observed->installation_pending);
    put_string(profile,"cert_mode",string_member(s->config,"easy_cert_mode","pin"));
    put_string(profile,"platform",string_member(s->config,"easy_client_platform","windows"));
    json_object_object_add(out,"client_profile",profile); json_object_object_add(out,"client_targets",client_targets()); return out;
}

J *project_diagnostics(Snapshot *s,const ReadCapabilities *observed,bool running) {
    J *out=json_object_new_object(),*users=public_users(s->users);
    size_t count=json_object_array_length(users),password_resets=0;
    for(size_t i=0;i<count;i++) if(flag(json_object_array_get_idx(users,i),"needs_password")) password_resets++;
    json_object_put(users);
    const char *version=observed->version ? observed->version : "unknown";
    put_int(out,"api_version",API_VERSION);
    put_string(out,"ui_version",observed->ui_version ? observed->ui_version : "unknown");
    put_string(out,"version",version); put_bool(out,"supported",service_version_supported(version));
    put_bool(out,"running",running); put_bool(out,"settings_supported",settings_supported(s));
    put_int(out,"accounts",(int64_t)count); put_int(out,"password_resets",(int64_t)password_resets);
    put_int(out,"dns_entries",(int64_t)json_object_array_length(s->dns));
    put_int(out,"split_routes",(int64_t)json_object_array_length(s->routes));
    return out;
}

J *backend_diagnostics(Error *error) {
    Snapshot snapshot={0}; if(!snapshot_open(&snapshot,error)) return NULL;
    char version[64],ui[65]; Error service_error={0},cert_error={0},proxy_error={0};
    ReadCapabilities observed={.version=service_version(version,&service_error) ? version : NULL,
        .ui_version=read_package_version("/lib/apk/db/installed",ui) ? ui : NULL};
    J *out=project_diagnostics(&snapshot,&observed,service_running());
    J *trust=distribution_status(&snapshot,&cert_error);
    put_bool(out,"certificates_ready",flag(trust,"certificates_ready")); json_object_put(trust);
    J *proxy=proxy_diagnostics(&snapshot.uci,snapshot.config,NULL,&proxy_error);
    if(proxy) json_object_object_add(out,"proxy",proxy);
    else put_string(out,"proxy_status",proxy_error.code ? proxy_error.code : "unavailable");
    put_bool(out,"installation_pending",record_pending(INSTALL_PENDING) || record_pending(INSTALL_NETWORK));
    put_bool(out,"recovery_pending",recovery_pending());
    if(!snapshot_current(&snapshot,error)) { json_object_put(out); out=NULL; }
    snapshot_close(&snapshot); return out;
}

static J *guard_status_query(const char *peer) {
    J *out=guard_saved_status(GUARD_ROOT,peer,monotonic_ms()/1000,true);
    if(!field_eq(out,"phase","disabled")) return out;
    if(!peer) { put_bool(out,"available",false); return out; }
    Snapshot snapshot={0}; GuardInfo info={0}; Error error={0};
    bool possible=maintenance_state_clear(&error) && snapshot_open(&snapshot,&error) && guard_preflight(&snapshot,peer,&info,&error) && snapshot_current(&snapshot,&error);
    if(possible) {
        put_string(out,"proxy",info.proxy->name); put_string(out,"proxy_label",info.proxy->label);
        put_string(out,"lan",info.lan); put_string(out,"admin",info.admin); put_string(out,"pool",info.pool.cidr);
        if(!service_running()) possible=fail(&error,"guard_requires_ocserv");
        else if(!guard_watch_running()) possible=fail(&error,"guard_worker_failed");
    }
    snapshot_close(&snapshot);
    put_bool(out,"available",possible);
    if(possible) json_object_array_add(member(out,"allowed_actions"),json_object_new_string("enable"));
    else put_string(out,"reason",error.code ? error.code : "guard_unavailable");
    return out;
}
J *backend_query(const char *method,J *request,const BackendPermissions *permissions,const char *peer,Error *error) {
    if(str_eq(method,"guard-log")) return guard_log_read();
    bool data=str_eq(method,"data"),summary=str_eq(method,"status"),online=str_eq(method,"online"),
        client=str_eq(method,"client-status"),export=str_eq(method,"download"),proxy=str_eq(method,"proxy-status"),guard=str_eq(method,"guard-status");
    if(!data && !summary && !online && !client && !export && !proxy && !guard) { fail(error,"bad_request"); return NULL; }
    const char *guard_peer=permissions && permissions->write && permissions->settings && permissions->guard ? peer : NULL;
    if(guard) return guard_status_query(guard_peer);
    if(online || summary) {
        bool running=service_running(); J *out=online_status(running,false,summary ? ONLINE_SUMMARY : ONLINE_DETAILS,error);
        if(out) {
            put_bool(out,"running",running);
            if(summary) {
                put_bool(out,"recovery_pending",recovery_pending());
                json_object_object_add(out,"guard",guard_saved_status(GUARD_ROOT,guard_peer,monotonic_ms()/1000,false));
            }
        }
        return out;
    }

    Snapshot snapshot={0}; if(!snapshot_open(&snapshot,error)) return NULL;
    J *out=NULL;
    if(client) out=distribution_status(&snapshot,error);
    else if(export) out=distribution_export(&snapshot,request,error);
    else if(proxy) {
        out=proxy_diagnostics(&snapshot.uci,snapshot.config,NULL,error);
        if(out && !snapshot_current(&snapshot,error)) { json_object_put(out); out=NULL; }
    }
    else {
        bool running=service_running(); out=online_status(running,false,ONLINE_SUMMARY,error);
        if(out) {
            put_bool(out,"running",running);
            Error ignored={0}; File kernel={0};
            char version[64],ui[65];
            ReadCapabilities observed={.version=service_version(version,&ignored) ? version : NULL,
                .ui_version=read_package_version("/lib/apk/db/installed",ui) ? ui : NULL,
                .terminate=occtl_supports_terminate(),.autostart=service_command("ocserv",1,"enabled",&ignored),
                .installation_pending=record_pending(INSTALL_PENDING) || record_pending(INSTALL_NETWORK)};
            file_read("/proc/sys/net/mptcp/enabled",16,&kernel,&ignored);
            observed.mptcp=mptcp_policy(kernel.data,kernel.length); file_free(&kernel);
            J *configuration=project_configuration(&snapshot,permissions,&observed);
            json_object_object_foreach(configuration,key,value) json_object_object_add(out,key,json_object_get(value));
            json_object_put(configuration);
            put_bool(out,"recovery_pending",recovery_pending());
            json_object_object_add(out,"guard",guard_saved_status(GUARD_ROOT,guard_peer,monotonic_ms()/1000,false));
        }
    }
    snapshot_close(&snapshot); return out;
}
