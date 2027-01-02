#pragma once

#include <algorithm>

#include <nlohmann/json.hpp>

namespace maaweb::webui::schedule {

// ISO 星期，周一为 1，周日为 7。空数组表示没有选中任何一天。
inline bool valid_weekly_schedule(const nlohmann::json& days)
{
    return days.is_array() && std::ranges::all_of(days, [](const auto& day) {
        return day.is_number_integer() && day >= 1 && day <= 7;
    });
}

} // namespace maaweb::webui::schedule
