#include "devtools.h"

#include <cstdlib>
#include <cstring>

namespace maaweb::desktop {

bool devtools_enabled_from_env()
{
    const char* value = std::getenv("MAAWEB_DEVTOOLS");
    return value != nullptr && std::strcmp(value, "1") == 0;
}

} // namespace maaweb::desktop
