#pragma once
#include "platform.h"
#include <netioapi.h>

namespace vpn {
// A single owner for the machine-wide routing table, across client instances.
class RouteRecovery {
public:
    ~RouteRecovery() { reset(); }
    bool acquire(std::wstring &error);
    void reset();
    const std::filesystem::path &directory() const { return directory_; }
private:
    Handle mutex_;
    std::filesystem::path directory_;
};
// Parse the helper's bounded journal before performing any OS mutation.
bool parse_owned_routes(const std::string &text, std::vector<MIB_IPFORWARD_ROW2> &rows);
bool owned_route_matches(const MIB_IPFORWARD_ROW2 &owned, const MIB_IPFORWARD_ROW2 &current);
} // namespace vpn
