#pragma once

#include "schedule/game_calendar.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <optional>

#include <nlohmann/json.hpp>

namespace maaweb::webui::schedule {

// ISO 星期，周一为 1，周日为 7。空数组表示没有选中任何一天。
inline bool valid_weekly_schedule(const nlohmann::json& days)
{
    return days.is_array() && std::ranges::all_of(days, [](const auto& day) {
        return day.is_number_integer() && day >= 1 && day <= 7;
    });
}

struct WeeklyGate {
    bool run;
    std::optional<std::int64_t> next_due_at;
};

// 只需游戏历快照。下次命中从明天算起，仅勾选今天时为下周同一天。
inline WeeklyGate weekly_gate(const nlohmann::json& weekdays, const nlohmann::json& calendar)
{
    using namespace std::chrono;
    const int today = calendar.at("day_of_week");
    const auto selected = [&](int day) {
        return std::find(weekdays.begin(), weekdays.end(), day) != weekdays.end();
    };
    WeeklyGate result { selected(today), std::nullopt };
    if (weekdays.empty() || !calendar.contains("now"))
        return result;
    const auto tomorrow = next_yj_day_ms(
        calendar.at("now").get<std::int64_t>(), calendar.value("client_type", "Official"));
    for (int offset = 0; offset < 7; ++offset) {
        if (selected((today + offset) % 7 + 1)) {
            result.next_due_at = tomorrow + duration_cast<milliseconds>(days { offset }).count();
            break;
        }
    }
    return result;
}

} // namespace maaweb::webui::schedule
