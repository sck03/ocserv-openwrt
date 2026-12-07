#include "route_recovery.h"
#include <algorithm>
#include <array>
#include <sstream>

namespace vpn {
namespace {
bool address(const std::string &text, ADDRESS_FAMILY family, SOCKADDR_INET &out) {
    out = {};
    out.si_family = family;
    return InetPtonA(family, text.c_str(), family == AF_INET
        ? static_cast<void *>(&out.Ipv4.sin_addr) : static_cast<void *>(&out.Ipv6.sin6_addr)) == 1;
}
bool same_address(const SOCKADDR_INET &a, const SOCKADDR_INET &b) {
    if (a.si_family != b.si_family) return false;
    return a.si_family == AF_INET ? a.Ipv4.sin_addr.s_addr == b.Ipv4.sin_addr.s_addr :
        memcmp(&a.Ipv6.sin6_addr, &b.Ipv6.sin6_addr, sizeof(IN6_ADDR)) == 0;
}
bool decimal(const std::string &s, unsigned long &value, unsigned long maximum) {
    if (s.empty() || s.size() > 10) return false;
    value = 0;
    for (unsigned char c : s) {
        if (c < '0' || c > '9' || value > maximum / 10 ||
            (value == maximum / 10 && static_cast<unsigned long>(c - '0') > maximum % 10)) return false;
        value = value * 10 + c - '0';
    }
    return true;
}
bool recover(const std::filesystem::path &file, std::wstring &error) {
    std::string text;
    std::vector<MIB_IPFORWARD_ROW2> owned;
    if (!read_file(file, text, error, 32768) || !parse_owned_routes(text, owned)) return false;
    PMIB_IPFORWARD_TABLE2 table = nullptr;
    DWORD code = GetIpForwardTable2(AF_UNSPEC, &table);
    if (code != NO_ERROR) { error = system_error(code); return false; }
    bool ok = true;
    for (const auto &route : owned) {
        for (ULONG i = 0; i < table->NumEntries; ++i) {
            const auto &current = table->Table[i];
            if (!owned_route_matches(route, current)) continue;
            code = DeleteIpForwardEntry2(&current);
            if (code != NO_ERROR && code != ERROR_NOT_FOUND) {
                error = system_error(code);
                ok = false;
            }
        }
    }
    FreeMibTable(table);
    if (!ok) return false;
    if (!DeleteFileW(file.c_str())) { error = system_error(GetLastError()); return false; }
    auto log = file; log.replace_extension();
    DeleteFileW(log.c_str());
    return true;
}
} // namespace
bool parse_owned_routes(const std::string &text, std::vector<MIB_IPFORWARD_ROW2> &rows) {
    rows.clear();
    if (text.size() > 32768) return false;
    std::vector<MIB_IPFORWARD_ROW2> parsed;
    std::istringstream input(text);
    std::string line;
    while (std::getline(input, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        if (parsed.size() >= 256 || std::count(line.begin(), line.end(), '\t') != 3) return false;
        std::array<std::string, 4> fields;
        std::istringstream record(line);
        for (auto &field : fields) if (!std::getline(record, field, '\t')) return false;
        if (record.peek() != std::char_traits<char>::eof() ||
            (fields[3] != "g" && fields[3] != "e")) return false;
        ADDRESS_FAMILY family;
        if (fields[0] == "4") family = AF_INET;
        else if (fields[0] == "6") family = AF_INET6;
        else return false;
        auto slash = fields[1].find('/');
        if (slash == std::string::npos) return false;
        MIB_IPFORWARD_ROW2 row{};
        if (!address(fields[1].substr(0, slash), family, row.DestinationPrefix.Prefix)) return false;
        auto mask = fields[1].substr(slash + 1);
        if (family == AF_INET) {
            SOCKADDR_INET subnet{};
            if (!address(mask, family, subnet)) return false;
            auto bits = ntohl(subnet.Ipv4.sin_addr.s_addr);
            auto host = ~bits;
            if ((host & (host + 1)) != 0 ||
                (ntohl(row.DestinationPrefix.Prefix.Ipv4.sin_addr.s_addr) & host)) return false;
            while (bits) { ++row.DestinationPrefix.PrefixLength; bits <<= 1; }
        } else {
            unsigned long length;
            if (!decimal(mask, length, 128)) return false;
            row.DestinationPrefix.PrefixLength = static_cast<UINT8>(length);
            const auto *bytes = row.DestinationPrefix.Prefix.Ipv6.sin6_addr.u.Byte;
            for (unsigned bit = static_cast<unsigned>(length); bit < 128; ++bit)
                if (bytes[bit / 8] & (1u << (7 - bit % 8))) return false;
            auto space = fields[2].find(' ');
            unsigned long index;
            if (space == std::string::npos || !decimal(fields[2].substr(0, space), index, 0xfffffffful) || !index)
                return false;
            row.InterfaceIndex = index;
            fields[2].erase(0, space + 1);
        }
        if (!address(fields[2], family, row.NextHop)) return false;
        parsed.push_back(row);
    }
    rows = std::move(parsed);
    return true;
}
bool owned_route_matches(const MIB_IPFORWARD_ROW2 &owned, const MIB_IPFORWARD_ROW2 &current) {
    return current.Protocol == MIB_IPPROTO_NETMGMT &&
        (!owned.InterfaceIndex || current.InterfaceIndex == owned.InterfaceIndex) &&
        owned.DestinationPrefix.PrefixLength == current.DestinationPrefix.PrefixLength &&
        same_address(owned.DestinationPrefix.Prefix, current.DestinationPrefix.Prefix) &&
        same_address(owned.NextHop, current.NextHop);
}
bool RouteRecovery::acquire(std::wstring &error) {
    if (mutex_) return true;
    Handle candidate(CreateMutexW(nullptr, FALSE, L"Global\\Lansyra.NetworkRoutes"));
    DWORD result = candidate ? WaitForSingleObject(candidate.get(), 0) : WAIT_FAILED;
    if (result != WAIT_OBJECT_0 && result != WAIT_ABANDONED) {
        error = L"另一个客户端正在使用 VPN 网络，或无法获取网络锁。 / VPN network is in use or its lock is unavailable.";
        return false;
    }
    mutex_ = std::move(candidate);
    wchar_t temporary[32768]{};
    DWORD length = GetTempPathW(32768, temporary);
    if (!length || length >= 32768) { error = system_error(GetLastError()); return false; }
    directory_ = std::filesystem::path(temporary) / L"Lansyra-network";
    std::error_code ec;
    std::filesystem::create_directories(directory_, ec);
    if (ec || (GetFileAttributesW(directory_.c_str()) & FILE_ATTRIBUTE_REPARSE_POINT)) {
        error = L"无法访问 VPN 路由恢复目录。 / Cannot access VPN route recovery directory.";
        return false;
    }
    unsigned count = 0;
    for (const auto &entry : std::filesystem::directory_iterator(directory_)) {
        const auto name = entry.path().filename().wstring();
        if (name.size() != 43 || name.substr(32) != L".log.routes" ||
            name.substr(0, 32).find_first_not_of(L"0123456789abcdef") != std::wstring::npos) continue;
        if (++count > 64 || !entry.is_regular_file() ||
            (GetFileAttributesW(entry.path().c_str()) & FILE_ATTRIBUTE_REPARSE_POINT) ||
            !recover(entry.path(), error)) {
            error = L"VPN 路由恢复失败，记录已保留： / Route recovery failed; retained: " + entry.path().wstring() + L" " + error;
            return false;
        }
    }
    return true;
}
void RouteRecovery::reset() {
    if (mutex_) ReleaseMutex(mutex_.get());
    mutex_ = Handle();
}
} // namespace vpn
