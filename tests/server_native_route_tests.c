/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "route_policy.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static unsigned checks;
#define CHECK(x) do { checks++; if(!(x)) { fprintf(stderr,"check failed at %s:%d: %s\n",__FILE__,__LINE__,#x); exit(1); } } while(0)
static J *decode(const char *text) { Error error={0}; J *row=parse_json(text,strlen(text),false,&error); CHECK(row && !error.code); return row; }
static void preempt(const char *text,bool expected) { Error error={0}; J *rows=decode(text); CHECK(routes_preemptions(rows,&error)==expected); CHECK(expected ? !error.code : str_eq(error.code,"access_route_conflict")); json_object_put(rows); }
int main(void) {
    Error error={0}; J *settings=settings_defaults(); put_string(settings,"account_policy","1"); put_string(settings,"home_network","192.168.19.0/24");
    put_string(settings,"direct_gateway","192.168.19.1"); put_string(settings,"direct_dns","192.168.19.1");
    J *spec=route_spec(settings,"br-lan","192.168.19.254",&error); CHECK(spec && !error.code);
    J *entries=route_entries(spec,&error); CHECK(entries && json_object_array_length(member(entries,"rules"))==3 && json_object_array_length(member(entries,"routes"))==3);
    J *rules=json_clone(member(entries,"rules")),*routes=json_clone(member(entries,"routes")),*found=routes_owned(spec,rules,routes,&error);
    CHECK(found && json_object_object_length(member(found,"rule"))==3 && json_object_object_length(member(found,"route"))==3); json_object_put(found);
    /* iproute2 can split a prefix into address + length fields. */
    J *first=json_object_array_get_idx(rules,0); put_string(first,"src","10.77.0.0"); put_int(first,"srclen",24); put_string(first,"dst","192.168.19.0"); put_int(first,"dstlen",24);
    found=routes_owned(spec,rules,routes,&error); CHECK(found); json_object_put(found);
    /* Real ip -N output from the OpenWrt upgrade: table IDs and the
     * unreachable default's type are decimal strings, not symbolic names. */
    J *numeric=decode("[{\"dst\":\"default\",\"gateway\":\"192.168.19.1\",\"dev\":\"br-lan\",\"metric\":10,\"flags\":[],\"table\":177},"
        "{\"type\":\"7\",\"dst\":\"default\",\"metric\":42760,\"flags\":[],\"table\":177},"
        "{\"dst\":\"192.168.19.0/24\",\"dev\":\"br-lan\",\"scope\":\"253\",\"prefsrc\":\"192.168.19.254\",\"flags\":[],\"table\":177}]");
    found=routes_owned(spec,rules,numeric,&error); CHECK(found && json_object_object_length(member(found,"route"))==3); json_object_put(found);
    put_int(json_object_array_get_idx(numeric,0),"type",1);
    found=routes_owned(spec,rules,numeric,&error); CHECK(found); json_object_put(found);
    put_string(json_object_array_get_idx(numeric,1),"type","6"); /* A foreign blackhole route isn't owned. */
    found=routes_owned(spec,rules,numeric,&error); CHECK(!found && str_eq(error.code,"access_route_conflict")); error.code=NULL; json_object_put(numeric);
    put_int(first,"fwmark",1); found=routes_owned(spec,rules,routes,&error); CHECK(!found && str_eq(error.code,"access_route_conflict")); error.code=NULL; json_object_object_del(first,"fwmark");
    J *duplicate=json_clone(rules); json_object_array_add(duplicate,json_clone(first)); found=routes_owned(spec,duplicate,routes,&error); CHECK(!found && str_eq(error.code,"access_route_conflict")); error.code=NULL; json_object_put(duplicate);
    J *flags=decode("[\"onlink\"]"); json_object_object_add(json_object_array_get_idx(routes,0),"flags",flags);
    found=routes_owned(spec,rules,routes,&error); CHECK(!found && str_eq(error.code,"access_route_conflict")); error.code=NULL; json_object_object_del(json_object_array_get_idx(routes,0),"flags");
    json_object_array_add(rules,decode("{\"priority\":32766,\"src\":\"all\",\"table\":\"main\"}"));
    found=routes_owned(spec,rules,routes,&error); CHECK(found); json_object_put(found);
    found=routes_owned(NULL,rules,routes,&error); CHECK(!found && str_eq(error.code,"access_route_conflict")); error.code=NULL;
    json_object_put(rules); json_object_put(routes); json_object_put(entries); json_object_put(spec);
    put_string(settings,"proxy_mode","gateway"); put_string(settings,"proxy_gateway","192.168.19.2"); put_string(settings,"proxy_dns","192.168.19.2");
    spec=route_spec(settings,"br-lan","192.168.19.254",&error); CHECK(spec); entries=route_entries(spec,&error); CHECK(entries);
    CHECK(json_object_array_length(member(entries,"rules"))==4 && json_object_array_length(member(entries,"routes"))==6);
    found=routes_owned(spec,member(entries,"rules"),member(entries,"routes"),&error); CHECK(found); json_object_put(found);
    put_string(spec,"home","192.168.19.3/24"); found=route_entries(spec,&error); CHECK(!found && str_eq(error.code,"access_state_invalid")); error.code=NULL;
    CHECK(!route_spec(settings,"invalid device","192.168.19.254",&error)); json_object_put(spec); json_object_put(entries); json_object_put(settings);
    preempt("[{\"priority\":0,\"src\":\"all\",\"table\":\"local\"},{\"priority\":32766,\"src\":\"all\",\"table\":\"main\"}]",true);
    preempt("[{\"priority\":100,\"src\":\"all\",\"table\":81,\"fwmark\":\"0x80\",\"fwmask\":\"0xff\"}]",true);
    preempt("[{\"priority\":100,\"src\":\"all\",\"table\":81}]",false);
    preempt("[{\"priority\":100,\"src\":\"all\",\"table\":81,\"fwmark\":128,\"fwmask\":127}]",false);
    preempt("[{\"priority\":0,\"src\":\"all\",\"table\":255,\"fwmark\":1}]",false);
    preempt("[{\"priority\":100,\"src\":\"all\",\"table\":81,\"fwmark\":128,\"not\":true}]",false);
    preempt("[{\"priority\":100,\"src\":\"all\",\"table\":81,\"fwmark\":4294967296}]",false);
    preempt("[{\"priority\":1100,\"src\":\"10.77.0.0/24\",\"table\":177}]",true);
    printf("native routes: %u checks passed\n",checks); return 0;
}
