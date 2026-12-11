/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "policy.h"
#include <string.h>

static bool equal_member(J *first,J *second,const char *key) {
    return json_object_equal(member(first,key),member(second,key));
}
static bool access_changed(J *previous,J *proposed) {
    static const char *const keys[]={"account_policy","proxy_ipaddr","proxy_netmask","home_network","direct_gateway",
        "direct_dns","proxy_mode","proxy_gateway","proxy_dns","ipaddr","netmask","dns","route_mode","routes"};
    if(!field_eq(previous,"account_policy","1") && !field_eq(proposed,"account_policy","1")) return false;
    for(size_t i=0;i<sizeof(keys)/sizeof(keys[0]);i++) if(!equal_member(previous,proposed,keys[i])) return true;
    return false;
}
J *settings_impact(J *previous,J *proposed,bool running,bool proxy_changed,bool firewall_aligned,J *offloading,bool *changed,Error *error) {
    if(!json_object_is_type(previous,json_type_object) || !json_object_is_type(proposed,json_type_object) ||
       !json_object_is_type(offloading,json_type_object)) { fail(error,"bad_request"); return NULL; }
    bool differs=!json_object_equal(previous,proposed) || proxy_changed;
    if(changed) *changed=differs;
    J *impact=json_object_new_object();
    put_bool(impact,"vpn_restart",running && differs);
    put_bool(impact,"firewall_reload",!firewall_aligned);
    put_bool(impact,"account_rules",access_changed(previous,proposed) ||
        ((field_eq(previous,"account_policy","1") || field_eq(proposed,"account_policy","1")) && (proxy_changed || !firewall_aligned)));
    put_bool(impact,"proxy_restart",false);
    put_bool(impact,"next_start",!running && differs);
    J *flow=member(offloading,"impact"),*preserved=member(offloading,"preserved");
    if(flow) json_object_object_add(impact,"flow_offloading",json_clone(flow));
    if(preserved) json_object_object_add(impact,"offloading_preserved",json_clone(preserved));
    return impact;
}
