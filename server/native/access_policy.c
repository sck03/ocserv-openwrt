/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "policy.h"
#include <ctype.h>
#include <stdlib.h>
#include <string.h>

char *access_profile(J *settings,J *user,J *dns,Error *error) {
    if(!field_eq(settings,"account_policy","1")) return NULL;
    Pool pools[3]; if(!access_validate(settings,"all",pools,error)) return NULL;
    const char *mode=string_member(user,"access","direct");
    if(strcmp(mode,"direct") && strcmp(mode,"proxy")) { fail(error,"invalid_access_mode"); return NULL; }
    bool direct=!strcmp(mode,"direct"); Pool *pool=&pools[direct ? 0 : 1]; char mask[16]; mask4(pool->prefix,mask);
    Text output={0}; text_format(&output,"# Generated account policy; edit this account in LuCI.\nipv4-network = %s\nipv4-netmask = %s\nroute = default\nroute = %s\n",pool->address,mask,pools[2].cidr);
    if(direct || field_eq(settings,"proxy_mode","gateway")) text_format(&output,"dns = %s\n",string_member(settings,direct ? "direct_dns" : "proxy_dns",""));
    else for(size_t i=0;i<json_object_array_length(dns);i++) text_format(&output,"dns = %s\n",string_member(json_object_array_get_idx(dns,i),"ip",""));
    return text_take(&output);
}
static void chain(Text *out,const char *name,const char *type,const char *hook,int priority) {
    text_format(out,"add chain inet lansyra_access %s { type %s hook %s priority %d; policy accept; }\nflush chain inet lansyra_access %s\n",name,type,hook,priority,name);
}
char *access_nft(J *settings,const char *device,Error *error) {
    Pool pools[3]; if(!access_validate(settings,"all",pools,error)) return NULL;
    if(!device || !*device || strlen(device)>15) { fail(error,"access_topology_changed"); return NULL; }
    for(const char *p=device;*p;p++) if(!isalnum((unsigned char)*p) && !strchr("_.-",*p)) { fail(error,"access_topology_changed"); return NULL; }
    const char *direct="iifname \"vpns*\" meta iif . ip saddr @direct ", *proxy="iifname \"vpns*\" meta iif . ip saddr @proxy ";
    const char *dns=string_member(settings,"direct_dns",""), *proxy_dns=string_member(settings,"proxy_dns","");
    bool gateway=field_eq(settings,"proxy_mode","gateway"); Text out={0};
    text_add(&out,"add table inet lansyra_access\nadd set inet lansyra_access direct { typeof meta iif . ip saddr; }\nadd set inet lansyra_access proxy { typeof meta iif . ip saddr; }\n");
    chain(&out,"source","filter","prerouting",-310);
    text_format(&out,"add rule inet lansyra_access source iifname != \"vpns*\" ip saddr { %s, %s } drop\n",pools[0].cidr,pools[1].cidr);
    text_add(&out,"add rule inet lansyra_access source iifname \"vpns*\" meta nfproto != ipv4 drop\n");
    text_format(&out,"add rule inet lansyra_access source %sreturn\nadd rule inet lansyra_access source %sreturn\nadd rule inet lansyra_access source iifname \"vpns*\" drop\n",direct,proxy);
    chain(&out,"dns","nat","prerouting",-110);
    text_format(&out,"add rule inet lansyra_access dns %smeta l4proto { tcp, udp } th dport 53 dnat ip to %s\n",direct,dns);
    if(gateway) text_format(&out,"add rule inet lansyra_access dns %smeta l4proto { tcp, udp } th dport 53 dnat ip to %s\n",proxy,proxy_dns);
    chain(&out,"local_services","filter","prerouting",-190);
    text_format(&out,"add rule inet lansyra_access local_services %sfib daddr type local drop\n",direct);
    chain(&out,"after_proxy","filter","prerouting",-90);
    text_format(&out,"add rule inet lansyra_access after_proxy %smeta mark set 0\nadd rule inet lansyra_access after_proxy %sip daddr %s meta mark set 0\nadd rule inet lansyra_access after_proxy %sfib daddr type local drop\n",direct,proxy,pools[2].cidr,direct);
    chain(&out,"gateway","filter","prerouting",-89);
    if(gateway) text_format(&out,"add rule inet lansyra_access gateway %smeta mark set 0\nadd rule inet lansyra_access gateway %sfib daddr type local drop\n",proxy,proxy);
    chain(&out,"forward","filter","forward",-10);
    for(unsigned i=0;i<(gateway ? 2u : 1u);i++) {
        const char *prefix=i ? proxy : direct, *destination=i ? proxy_dns : dns;
        text_format(&out,"add rule inet lansyra_access forward %soifname != \"%s\" drop\nadd rule inet lansyra_access forward %sct status dnat meta l4proto { tcp, udp } th dport != 53 drop\nadd rule inet lansyra_access forward %sct status dnat ip daddr != %s drop\n",prefix,device,prefix,prefix,destination);
    }
    chain(&out,"nat","nat","postrouting",99);
    text_format(&out,"add rule inet lansyra_access nat iifname \"vpns*\" oifname \"%s\" ip saddr { %s, %s } masquerade\n",device,pools[0].cidr,pools[1].cidr);
    return text_take(&out);
}
