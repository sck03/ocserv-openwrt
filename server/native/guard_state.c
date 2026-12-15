/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "guard_state.h"
#include "guard_nft.h"
#include "proxy_config.h"
#include <stdlib.h>
#include <string.h>

typedef enum { INVALID, QUEUED, APPLYING, PENDING, ENABLED, RESTORING, RECOVERY_FAILED } Phase;
static const char *const phases[]={NULL,"queued","applying","pending","enabled","restoring","recovery_failed"};
const char *const guard_packages[GUARD_PACKAGE_COUNT]={"firewall","dhcp","openclash","nikki","momo","ocserv"};
typedef struct { const char *package,*id,*key; } OpKey;

static Phase phase(J *state) {
    const char *name=string_value(member(state,"phase"));
    for(size_t i=1;i<sizeof(phases)/sizeof(phases[0]);i++) if(str_eq(name,phases[i])) return (Phase)i;
    return INVALID;
}
static bool option_value(J *value) {
    if(string_value(value) || (json_object_is_type(value,json_type_boolean) && !json_object_get_boolean(value))) return true;
    if(!array_limit(value,4096) || !json_object_array_length(value)) return false;
    for(size_t i=0;i<json_object_array_length(value);i++) if(!string_value(json_object_array_get_idx(value,i))) return false;
    return true;
}
static bool identifier(const char *value) {
    static const char alphabet[]="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_";
    return value && *value && strlen(value)<=128 && strspn(value,alphabet)==strlen(value);
}
static bool absent(J *value) { return json_object_is_type(value,json_type_boolean) && !json_object_get_boolean(value); }
static bool saved_file(J *value) { return absent(value) || string_value(value); }
static bool section_value(J *value) {
    if(absent(value)) return true;
    if(!json_object_is_type(value,json_type_object) || !identifier(string_value(member(value,".type")))) return false;
    json_object_object_foreach(value,key,item) {
        if(!str_eq(key,".type") && (!identifier(key) || !option_value(item) || absent(item))) return false;
    }
    return true;
}
static bool integer_range(J *value,uint64_t min,uint64_t max) {
    if(!json_object_is_type(value,json_type_int) || json_object_get_int64(value)<0) return false;
    uint64_t number=json_object_get_uint64(value); return number>=min && number<=max;
}
static bool token_valid(const char *value) {
    return value && strlen(value)==32 && strspn(value,"0123456789abcdefABCDEF")==32;
}
static bool selected_package(const char *name,const ProxyProvider *proxy,bool accounts) {
    return str_eq(name,"firewall") || str_eq(name,"dhcp") || str_eq(name,"ocserv") || (!accounts && str_eq(name,proxy->name));
}
static int key_order(const void *a,const void *b) {
    const OpKey *x=a,*y=b; int cmp=strcmp(x->package,y->package);
    if(!cmp) cmp=strcmp(x->id,y->id);
    return cmp ? cmp : strcmp(x->key,y->key);
}
static bool operations_valid(J *ops,const ProxyProvider *proxy,bool accounts) {
    if(!array_limit(ops,4096) || !json_object_array_length(ops)) return false;
    size_t count=json_object_array_length(ops); OpKey *keys=allocate(count,sizeof(*keys)); bool ok=true;
    for(size_t i=0;i<count;i++) {
        J *op=json_object_array_get_idx(ops,i),*key=member(op,"key");
        const char *name=string_value(member(op,"package")),*id=string_value(member(op,"id")),*option=string_value(key);
        J *before=member(op,"before"),*after=member(op,"after");
        if(!selected_package(name,proxy,accounts) || !identifier(id) ||
            (key ? !identifier(option) || !option_value(before) || !option_value(after) : !section_value(before) || !section_value(after))) {
            ok=false; break;
        }
        keys[i]=(OpKey){.package=name,.id=id,.key=option ? option : ""};
    }
    if(ok) {
        qsort(keys,count,sizeof(*keys),key_order);
        for(size_t i=1;i<count;i++) {
            OpKey *a=&keys[i-1],*b=&keys[i];
            if(str_eq(a->package,b->package) && str_eq(a->id,b->id) && (!*a->key || str_eq(a->key,b->key))) { ok=false; break; }
        }
    }
    free(keys); return ok;
}
static bool files_valid(J *files,const ProxyProvider *proxy,bool accounts) {
    bool template=proxy->ingress && !accounts;
    if(!array_limit(files,3) || json_object_array_length(files)!=(template ? 3u : 2u)) return false;
    const char *template_path=str_eq(proxy->name,"nikki") ? "/etc/nikki/ucode/hijack.ut" : "/etc/momo/ucode/hijack.ut";
    unsigned seen=0;
    for(size_t i=0;i<json_object_array_length(files);i++) {
        J *file=json_object_array_get_idx(files,i); const char *path=string_value(member(file,"path"));
        unsigned bit=str_eq(path,GUARD_LOCAL_FILE) ? 1 : str_eq(path,GUARD_RULE_FILE) ? 2 : template && str_eq(path,template_path) ? 4 : 0;
        if(!bit || (seen&bit) || !saved_file(member(file,"before")) || !string_value(member(file,"after"))) return false;
        seen|=bit;
    }
    return true;
}
bool guard_state_validate(J *state,Error *error) {
    Phase p=phase(state);
    J *started=member(state,"started"),*before=member(state,"before"),*info=member(state,"info");
    const ProxyProvider *proxy=proxy_provider(string_value(member(info,"proxy"))); uint32_t ip;
    if(p==INVALID || !integer_range(member(state,"version"),5,5) || !integer_range(member(state,"deadline"),0,INT64_MAX) ||
        !json_object_is_type(started,json_type_boolean) || !json_object_is_type(member(state,"was_running"),json_type_boolean) ||
        !proxy || !proxy->enabled_option || !ipv4(string_value(member(info,"lan")),&ip) ||
        !ipv4(string_value(member(info,"admin")),&ip) || !ipv4(string_value(member(info,"pool")),&ip) ||
        !integer_range(member(info,"prefix"),8,30) || !json_object_is_type(member(info,"account_policy"),json_type_boolean) ||
        !json_object_is_type(member(info,"udp_enabled"),json_type_boolean)) return fail(error,"guard_state_invalid");
    bool accounts=flag(info,"account_policy");
    if(accounts) {
        const char *cidr=string_value(member(info,"proxy_pool")),*slash=cidr ? strchr(cidr,'/') : NULL;
        size_t len=slash ? (size_t)(slash-cidr) : 0; uint64_t bits; char address[16];
        if(!len || len>=sizeof(address) || !decimal(slash+1,30,&bits) || bits<8) return fail(error,"guard_state_invalid");
        memcpy(address,cidr,len); address[len]=0;
        if(!ipv4(address,&ip)) return fail(error,"guard_state_invalid");
    } else if(member(info,"proxy_pool")) return fail(error,"guard_state_invalid");
    bool began=json_object_get_boolean(started);
    if((p==QUEUED && began) || ((p==APPLYING || p==PENDING || p==ENABLED) && !began)) return fail(error,"guard_state_invalid");
    J *token=member(state,"token");
    if((p==ENABLED && token) || ((p==QUEUED || p==APPLYING || p==PENDING || token) && !token_valid(string_value(token))))
        return fail(error,"guard_state_invalid");
    J *owner=member(state,"nft_owner");
    if(owner && !guard_nft_owner_valid(string_value(owner))) return fail(error,"guard_state_invalid");
    if(!json_object_is_type(before,json_type_object) || (size_t)json_object_object_length(before)!=GUARD_PACKAGE_COUNT)
        return fail(error,"guard_state_invalid");
    for(size_t i=0;i<GUARD_PACKAGE_COUNT;i++) if(!saved_file(member(before,guard_packages[i]))) return fail(error,"guard_state_invalid");
    return (operations_valid(member(state,"ops"),proxy,accounts) && files_valid(member(state,"files"),proxy,accounts)) || fail(error,"guard_state_invalid");
}
static bool same_peer(J *state,const char *trusted_peer) {
    uint32_t actual,expected;
    return ipv4(trusted_peer,&actual) && ipv4(string_value(member(member(state,"info"),"admin")),&expected) && actual==expected;
}
static bool same_token(J *state,const char *token) {
    const char *expected=string_value(member(state,"token"));
    if(!expected || !token_valid(token)) return false;
    unsigned diff=0; for(size_t i=0;i<32;i++) diff|=(unsigned char)expected[i]^(unsigned char)token[i];
    return !diff;
}
static uint64_t deadline(J *state) { return json_object_get_uint64(member(state,"deadline")); }
static bool can_disable(Phase p) { return p==ENABLED || p==PENDING || p==QUEUED || p==RECOVERY_FAILED; }
static bool can_confirm(J *state,Phase p,uint64_t now,const char *peer) {
    return p==PENDING && now<deadline(state) && same_peer(state,peer);
}
bool guard_transition(J *state,GuardEvent event,uint64_t now,const char *peer,const char *token,Error *error) {
    if(!guard_state_validate(state,error)) return false;
    Phase p=phase(state),next=INVALID;
    switch(event) {
    case GUARD_START:
        if(p!=QUEUED || now>=deadline(state)) return fail(error,"guard_confirmation_expired");
        put_bool(state,"started",true); next=APPLYING; break;
    case GUARD_APPLIED:
        if(p!=APPLYING || now>INT64_MAX-120u) return fail(error,"guard_state_invalid");
        put_int(state,"deadline",(int64_t)(now+120)); next=PENDING; break;
    case GUARD_CONFIRM:
        if(!can_confirm(state,p,now,peer) || !same_token(state,token))
            return fail(error,"guard_confirmation_expired");
        json_object_object_del(state,"token"); next=ENABLED; break;
    case GUARD_DISABLE:
        if(!can_disable(p)) return fail(error,"busy");
        json_object_object_del(state,"token"); next=RESTORING; break;
    default: return fail(error,"bad_action");
    }
    put_string(state,"phase",phases[next]); return true;
}
GuardWork guard_next_work(J *state,uint64_t now,bool boot,Error *error) {
    if(!state || !guard_state_validate(state,error)) return GUARD_IDLE;
    switch(phase(state)) {
    case QUEUED: return !boot && now<deadline(state) ? GUARD_APPLY : GUARD_RESTORE;
    case PENDING: return !boot && now<deadline(state) ? GUARD_WAIT : GUARD_RESTORE;
    case APPLYING: case RESTORING: return GUARD_RESTORE;
    case RECOVERY_FAILED: return boot ? GUARD_RESTORE : GUARD_IDLE;
    default: return GUARD_IDLE;
    }
}
const char *guard_public_failure(const char *value) {
    static const char *const codes[]={"guard_worker_failed","guard_firewall_failed","guard_dns_failed","guard_proxy_failed",
        "guard_confirmation_expired","stale_revision","pending_changes","restart_failed","config_check_failed",
        "guard_state_invalid","guard_section_conflict","write_failed","internal_error"};
    for(size_t i=0;i<sizeof(codes)/sizeof(codes[0]);i++) if(str_eq(value,codes[i])) return codes[i];
    return value ? "internal_error" : NULL;
}
static const char *failure_code(J *record) { return guard_public_failure(string_value(member(record,"failure"))); }
bool guard_state_load(const char *root,J **result,Error *error) {
    Text path={0}; text_format(&path,"%s/state.json",root); Error local={0};
    *result=file_json_read(path.data,GUARD_STATE_LIMIT,&local); text_free(&path);
    if(!local.code && (!*result || guard_state_validate(*result,&local))) return true;
    json_object_put(*result); *result=NULL;
    return fail(error,"guard_state_invalid");
}
J *guard_saved_status(const char *root,const char *peer,uint64_t now,bool include_last) {
    Text path={0}; Error error={0}; J *state=NULL,*out=json_object_new_object();
    J *actions=json_object_new_array(); json_object_object_add(out,"allowed_actions",actions);
    if(!guard_state_load(root,&state,&error)) {
        put_string(out,"phase","recovery_failed"); put_bool(out,"enabled",true); put_string(out,"reason","guard_state_invalid");
    } else if(state) {
        J *info=member(state,"info"); Phase p=phase(state); Text pool={0};
        const ProxyProvider *proxy=proxy_provider(string_value(member(info,"proxy")));
        text_format(&pool,"%s/%d",string_value(member(info,"pool")),json_object_get_int(member(info,"prefix")));
        put_string(out,"phase",phases[p]); put_bool(out,"enabled",true); put_string(out,"pool",pool.data); text_free(&pool);
        put_string(out,"proxy",proxy->name); put_string(out,"proxy_label",proxy->label);
        put_string(out,"lan",string_value(member(info,"lan"))); put_string(out,"admin",string_value(member(info,"admin")));
        if(p==PENDING) {
            uint64_t end=deadline(state);
            put_int(out,"remaining_seconds",end>now ? (int64_t)(end-now) : 0);
        }
        const char *failure=failure_code(state); if(failure) put_string(out,"reason",failure);
        if(ipv4(peer,NULL) && can_disable(p)) json_object_array_add(actions,json_object_new_string("disable"));
        if(can_confirm(state,p,now,peer)) {
            json_object_array_add(actions,json_object_new_string("confirm"));
            put_string(out,"token",string_value(member(state,"token")));
        }
    } else {
        put_string(out,"phase","disabled"); put_bool(out,"enabled",false);
        if(include_last) {
            text_format(&path,"%s/result.json",root);
            J *last=file_json_read(path.data,4096,&error); text_free(&path);
            if(flag(last,"restored") && integer_range(member(last,"preserved"),0,4099) && integer_range(member(last,"time"),0,INT64_MAX)) {
                J *view=json_object_new_object(); put_bool(view,"restored",true);
                put_int(view,"preserved",json_object_get_int64(member(last,"preserved"))); put_int(view,"time",json_object_get_int64(member(last,"time")));
                const char *failure=failure_code(last); if(failure) put_string(view,"failure",failure);
                json_object_object_add(out,"last",view);
            }
            json_object_put(last);
        }
    }
    json_object_put(state); return out;
}
