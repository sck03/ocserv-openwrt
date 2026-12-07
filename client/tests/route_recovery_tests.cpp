#include "route_recovery.h"
#include <iostream>
#include <stdexcept>
using namespace vpn;
void require(bool value) { if (!value) throw std::runtime_error("Route recovery assertion failed"); }
int main() {
    try {
        std::vector<MIB_IPFORWARD_ROW2> rows;
        require(parse_owned_routes("4\t198.18.33.179/255.255.255.255\t192.168.19.254\tg\r\n", rows));
        require(rows.size() == 1 && rows[0].DestinationPrefix.PrefixLength == 32);
        auto current = rows[0]; current.Protocol = static_cast<NL_ROUTE_PROTOCOL>(MIB_IPPROTO_NETMGMT);
        require(owned_route_matches(rows[0], current));
        current.NextHop.Ipv4.sin_addr.s_addr = 0;
        require(!owned_route_matches(rows[0], current));
        current = rows[0]; current.Protocol = static_cast<NL_ROUTE_PROTOCOL>(MIB_IPPROTO_LOCAL);
        require(!owned_route_matches(rows[0], current));
        require(parse_owned_routes("6\t2001:db8::/64\t12 fe80::1\te\n", rows));
        current = rows[0]; current.Protocol = static_cast<NL_ROUTE_PROTOCOL>(MIB_IPPROTO_NETMGMT);
        require(owned_route_matches(rows[0], current));
        current.InterfaceIndex = 13;
        require(!owned_route_matches(rows[0], current));
        for (const auto *invalid : {
            "4\t198.18.33.179/255.0.255.0\t192.168.19.254\tg\n",
            "4\t198.18.33.179/255.255.255.0\t192.168.19.254\tg\n",
            "4\t1.2.3.4/255.255.255.255\t1.2.3.5&whoami\tg\n",
            "6\t2001:db8::1/64\t12 fe80::1\te\n",
            "6\t2001:db8::/64\t0 fe80::1\te\n",
            "6\t2001:db8::/129\t12 fe80::1\te\n",
            "4\t1.2.3.4/255.255.255.255\t1.2.3.5\tg\textra\n"}) {
            require(!parse_owned_routes(invalid, rows)); require(rows.empty());
        }
        std::string oversized;
        for (int i = 0; i < 257; ++i) oversized += "4\t1.2.3.4/255.255.255.255\t1.2.3.5\tg\n";
        require(!parse_owned_routes(oversized, rows));
        require(parse_owned_routes("", rows) && rows.empty());
        std::cout << "Route recovery: exact ownership, malformed records and bounds passed\n";
        return 0;
    } catch (const std::exception &e) { std::cerr << e.what() << '\n'; return 1; }
}
