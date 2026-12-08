#pragma once
#include "session.h"
#include <array>

namespace vpn {
// Value-only presentation: no HWND, callbacks, session ownership or persistence.
struct ConnectionPresentation {
    std::wstring action, status, detail;
};
ConnectionPresentation present_connection(State state, const SessionStatus &status, bool active, Language language);
std::array<std::wstring, 7> present_statistics(const Statistics &statistics, Language language);
} // namespace vpn
