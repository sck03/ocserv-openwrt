#include "core_diagnostics.h"
#include <dlfcn.h>
#include <cstring>

namespace lansyra {
// Inspect the installed library on demand; Linux transport is owned by the
// distribution's NetworkManager helper, not our patched embedded builds.
std::string system_core_version() {
    void *library = dlopen("libopenconnect.so.5", RTLD_LAZY | RTLD_LOCAL);
    if (!library) return "unavailable";
    auto version = reinterpret_cast<const char *(*)()>(dlsym(library, "openconnect_get_version"));
    const char *value = version ? version() : nullptr;
    std::string result = value ? std::string(value, strnlen(value, 128)) : "unavailable";
    dlclose(library);
    return result;
}
}
