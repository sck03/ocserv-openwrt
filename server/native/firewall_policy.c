/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "policy.h"
#include "paths.h"
#include <stdio.h>

J *firewall_sections(J *settings,Error *error) {
    unsigned prefix;
    if(!prefix4(string_member(settings,"netmask",""),&prefix)) { fail(error,"invalid_pool"); return NULL; }
    J *sections=json_tokener_parse("{\"ocserv_vpn\":{\".type\":\"zone\",\"name\":\"ocvpn\",\"device\":[\"vpns+\"],\"input\":\"ACCEPT\",\"output\":\"ACCEPT\",\"forward\":\"REJECT\",\"mtu_fix\":\"1\"},\"ocserv_vpn_to_lan\":{\".type\":\"forwarding\",\"src\":\"ocvpn\",\"dest\":\"lan\"},\"ocserv_vpn_nat\":{\".type\":\"nat\",\"name\":\"ocserv VPN source NAT\",\"src\":\"lan\",\"proto\":\"all\",\"family\":\"ipv4\",\"target\":\"MASQUERADE\"},\"ocserv_vpn_entry\":{\".type\":\"rule\",\"name\":\"Allow ocserv from LAN\",\"src\":\"lan\",\"proto\":\"tcp\",\"target\":\"ACCEPT\"}}");
    char cidr[24]; snprintf(cidr,sizeof(cidr),"%s/%u",string_member(settings,"ipaddr",""),prefix);
    put_string(member(sections,"ocserv_vpn_nat"),"src_ip",cidr);
    put_string(member(sections,"ocserv_vpn_entry"),"dest_port",string_member(settings,"port",""));
    if(field_eq(settings,"udp","1")) {
        J *udp=json_clone(member(sections,"ocserv_vpn_entry"));
        put_string(udp,"name","Allow ocserv UDP from LAN"); put_string(udp,"proto","udp");
        const char *port=string_member(settings,"udp_port",""); put_string(udp,"dest_port",*port ? port : string_member(settings,"port",""));
        json_object_object_add(sections,"ocserv_vpn_entry_udp",udp);
    }
    if(field_eq(settings,"account_policy","1")) json_object_object_add(sections,"ocserv_account_policy",json_tokener_parse("{\".type\":\"include\",\"type\":\"nftables\",\"path\":\"" ACCESS_RULES_FILE "\",\"position\":\"ruleset-prepend\",\"enabled\":\"1\"}"));
    return sections;
}
