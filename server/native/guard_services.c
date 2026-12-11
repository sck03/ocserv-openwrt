/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "guard_services.h"
#include "guard_state.h"
#include "service.h"

static int check_firewall(const GuardServices *services) {
    const char *args[]={"/sbin/fw4","check",NULL};
    CommandOptions options={.timeout_ms=10000,.limit=COMMAND_LIMIT};
    if(!services || !services->commands.execute) return command_run(args,&options,NULL);
    Text output={0}; int rc=services->commands.execute(args,options.timeout_ms,&output,services->commands.context);
    text_free(&output); return rc;
}
static bool run_service(const GuardServices *services,const char *name,const char *verb,unsigned timeout,const char *code,Error *error) {
    ServiceRuntime service={0}; Error cause={0};
    if(services) { service.execute=services->commands.execute; service.context=services->commands.context; }
    return service_command_at(&service,name,timeout,verb,&cause) || fail(error,code);
}
static uint64_t now(const GuardServices *services) {
    return services && services->now_ms ? services->now_ms(services->context) : monotonic_ms();
}
static bool ready(const GuardServices *services,const char *proxy,bool managed) {
    if(proxy) return services && services->proxy_ready ? services->proxy_ready(proxy,managed,services->context) : proxy_ready(proxy,managed);
    return services && services->vpn_running ? services->vpn_running(services->context) : service_running();
}
static bool wait_ready(const GuardServices *services,const char *proxy,bool managed) {
    const unsigned interval=proxy ? 1000 : 100,timeout=proxy ? 30000 : 10000;
    uint64_t start=now(services);
    for(unsigned i=0;i<timeout/interval;i++) {
        bool running=ready(services,proxy,managed);
        uint64_t elapsed=now(services)-start;
        if(elapsed>=timeout) break;
        if(running) return true;
        if(i+1<timeout/interval) {
            unsigned pause=timeout-elapsed<interval ? (unsigned)(timeout-elapsed) : interval;
            if(services && services->pause) services->pause(pause,services->context);
            else delay_ms(pause);
        }
        if(now(services)-start>=timeout) break;
    }
    return false;
}
bool guard_reload_services(J *journal,GuardReload action,const GuardServices *services,Error *error) {
    bool apply=action==GUARD_RELOAD_APPLY;
    if((action!=GUARD_RELOAD_APPLY && action!=GUARD_RELOAD_RESTORE && action!=GUARD_RELOAD_BOOT) ||
       !guard_state_validate(journal,error) || !field_eq(journal,"phase",apply ? "applying" : "restoring"))
        return fail(error,"guard_state_invalid");
    if(action==GUARD_RELOAD_BOOT || !flag(journal,"started")) return true;
    const char *proxy=string_value(member(member(journal,"info"),"proxy"));
    J *ops=member(journal,"ops"); bool dns_changed=false;
    for(size_t i=0;i<json_object_array_length(ops) && !dns_changed;i++) dns_changed=field_eq(json_object_array_get_idx(ops,i),"package","dhcp");
    if(!apply && check_firewall(services)) return fail(error,"guard_firewall_failed");
    if(!run_service(services,"firewall","reload",20,"guard_firewall_failed",error) ||
       (dns_changed && !run_service(services,"dnsmasq","restart",20,"guard_dns_failed",error)) ||
       !run_service(services,proxy,"restart",90,"guard_proxy_failed",error)) return false;
    if(!wait_ready(services,proxy,apply)) return fail(error,"guard_proxy_failed");
    if(!flag(journal,"was_running")) return true;
    if(!services) online_invalidate();
    else if(services->invalidate_online) services->invalidate_online(services->context);
    return run_service(services,"ocserv","restart",20,"restart_failed",error) &&
        (wait_ready(services,NULL,false) || fail(error,"restart_failed"));
}
