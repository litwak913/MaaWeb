#include "http/debug_auth_bypass.h"

#include <cstdlib>
#include <cstring>

namespace maaweb::webui::http {

bool debug_auth_bypass_enabled()
{
#if defined(NDEBUG)
    return false;
#else
    const char* value = std::getenv("MAAWEB_DEBUG_NO_AUTH");
    return value != nullptr && std::strcmp(value, "1") == 0;
#endif
}

} // namespace maaweb::webui::http
