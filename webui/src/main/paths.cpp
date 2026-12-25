#include "main/paths.h"

#if defined(_WIN32)
#include <windows.h>
#elif defined(__APPLE__)
#include <mach-o/dyld.h>
#else
#include <unistd.h>
#endif

#include <string>
#include <string_view>
#include <vector>

namespace maaweb::webui {

std::filesystem::path executable_path()
{
#if defined(_WIN32)
    std::wstring buffer(MAX_PATH, L'\0');
    for (;;) {
        const DWORD length = ::GetModuleFileNameW(nullptr, buffer.data(),
            static_cast<DWORD>(buffer.size()));
        if (length == 0)
            return { };
        if (length < buffer.size()) {
            buffer.resize(length);
            return std::filesystem::path { buffer };
        }
        buffer.resize(buffer.size() * 2);
    }
#elif defined(__APPLE__)
    uint32_t size = 0;
    (void)::_NSGetExecutablePath(nullptr, &size);
    if (size == 0)
        return { };
    std::string buffer(size, '\0');
    if (::_NSGetExecutablePath(buffer.data(), &size) != 0)
        return { };
    buffer.resize(std::char_traits<char>::length(buffer.c_str()));
    return std::filesystem::path { buffer };
#else
    std::string buffer(4096, '\0');
    const auto length = ::readlink("/proc/self/exe", buffer.data(), buffer.size() - 1);
    if (length <= 0)
        return { };
    buffer.resize(static_cast<std::size_t>(length));
    return std::filesystem::path { buffer };
#endif
}

} // namespace maaweb::webui
