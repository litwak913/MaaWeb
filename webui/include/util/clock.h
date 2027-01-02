#pragma once

#include <chrono>
#include <cstdint>

namespace maaweb::webui::util {

inline std::int64_t system_now_ms()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch())
        .count();
}

} // namespace maaweb::webui::util
