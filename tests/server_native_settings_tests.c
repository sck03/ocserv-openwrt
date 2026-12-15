/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "policy.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned checks;
#define CHECK(x) do { checks++; if(!(x)) { fprintf(stderr,"check failed %s:%d: %s\n",__FILE__,__LINE__,#x); exit(1); } } while(0)
static J *object(const char *text) { Error error={0}; J *value=parse_json(text,strlen(text),false,&error); CHECK(value && !error.code); return value; }
static J *plan(J *before,J *after,bool running,bool proxy,bool firewall,J *flow,bool expected_change,bool expected_rules,bool expected_restart,bool expected_firewall,bool expected_next) {
    Error error={0}; bool changed=false; J *impact=settings_impact(before,after,running,proxy,firewall,flow,&changed,&error);
    CHECK(impact && !error.code && changed==expected_change);
    CHECK(flag(impact,"account_rules")==expected_rules && flag(impact,"vpn_restart")==expected_restart);
    CHECK(flag(impact,"firewall_reload")==expected_firewall && flag(impact,"next_start")==expected_next);
    CHECK(json_object_equal(member(impact,"flow_offloading"),member(flow,"impact")));
    CHECK(json_object_equal(member(impact,"offloading_preserved"),member(flow,"preserved")));
    return impact;
}
static void restart_confirmation(void) {
    Error error={0}; char *candidate=copy_string("candidate"); J *request=object("{}");
    CHECK(settings_confirm_restart(request,false,&candidate,&error) && candidate && !error.code); free(candidate);
    candidate=copy_string("missing-confirmation");
    CHECK(!settings_confirm_restart(request,true,&candidate,&error) && !candidate && str_eq(error.code,"restart_confirmation_required")); error.code=NULL;
    candidate=copy_string("denied"); J *denied=object("{\"allow_restart\":false}");
    CHECK(!settings_confirm_restart(denied,true,&candidate,&error) && !candidate && str_eq(error.code,"restart_confirmation_required")); error.code=NULL;
    candidate=copy_string("confirmed"); J *allowed=object("{\"allow_restart\":true}");
    CHECK(settings_confirm_restart(allowed,true,&candidate,&error) && candidate && !strcmp(candidate,"confirmed") && !error.code); free(candidate);
    json_object_put(request); json_object_put(denied); json_object_put(allowed);
}
static void validated_plan(void) {
    Error error={0}; J *input=settings_defaults(),*details=json_object_new_object();
    put_string(input,"route_mode","all"); json_object_object_add(input,"dns",object("[\"10.77.0.1\"]"));
    put_string(input,"easy_public_url","vpn.example.com:10443/");
    J *routes=json_object_new_array(); json_object_object_add(input,"routes",routes);
    for(int i=0;i<=SETTINGS_ROUTE_LIMIT;i++) json_object_array_add(routes,json_object_new_string("192.0.2.0/24"));
    J *result=settings_validate_plan(input,details,&error);
    CHECK(result && !error.code && !member(result,"capacity") && !member(result,"bandwidth"));
    J *values=member(result,"settings"),*capacity=capacity_describe(values,&error),*bandwidth=bandwidth_plan(values,&error);
    CHECK(field_eq(values,"easy_public_url","https://vpn.example.com:10443"));
    CHECK(json_object_array_length(member(result,"routes"))==0);
    put_string(input,"route_mode","split");
    CHECK(!settings_validate(input,&error) && str_eq(error.code,"invalid_routes"));
    CHECK(json_object_equal(capacity,member(details,"capacity")) && json_object_equal(bandwidth,member(details,"bandwidth")));
    json_object_put(capacity); json_object_put(bandwidth); json_object_put(details); json_object_put(result); json_object_put(input);
}
int main(void) {
    validated_plan();
    restart_confirmation();
    J *flow=object("{\"impact\":\"disable\",\"preserved\":2}");
    J *before=object("{\"account_policy\":\"0\",\"port\":\"10443\",\"dns\":[],\"routes\":[]}");
    J *same=json_clone(before); J *impact=plan(before,same,true,false,true,flow,false,false,false,false,false); json_object_put(impact);
    put_string(same,"port","10444"); impact=plan(before,same,true,false,true,flow,true,false,true,false,false); json_object_put(impact);
    impact=plan(before,same,false,false,true,flow,true,false,false,false,true); json_object_put(impact);
    impact=plan(before,before,true,true,true,flow,true,false,true,false,false); json_object_put(impact);
    J *active=json_clone(before); put_string(active,"account_policy","1");
    impact=plan(active,active,true,true,false,flow,true,true,true,true,false); json_object_put(impact);
    J *pool=json_clone(active); put_string(pool,"home_network","192.0.2.0/24");
    impact=plan(active,pool,false,false,true,flow,true,true,false,false,true); json_object_put(impact);
    J *minimal=object("{}"); impact=plan(before,before,false,false,true,minimal,false,false,false,false,false);
    CHECK(!member(impact,"flow_offloading") && !member(impact,"offloading_preserved"));
    json_object_put(impact); json_object_put(minimal); json_object_put(pool); json_object_put(active); json_object_put(same); json_object_put(before); json_object_put(flow);
    printf("native settings impact: %u checks passed\n",checks); return 0;
}
