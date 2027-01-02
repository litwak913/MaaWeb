#include "schedule/preview.h"

#include "schedule/game_calendar.h"

#include <algorithm>
#include <utility>

#include <nlohmann/json.hpp>

namespace maaweb::webui::schedule {

nlohmann::json preview(std::int64_t now_ms, std::string_view client_type, nlohmann::json entries)
{
    const bool all_skipped = std::ranges::none_of(entries,
        [](const nlohmann::json& entry) { return entry.at("run").get<bool>(); });
    return {
        { "now", now_ms },
        { "client_type", client_type },
        { "yj", {
                    { "day", yj_date_key(now_ms, client_type) },
                    { "week", yj_week_key(now_ms, client_type) },
                    { "month", yj_month_key(now_ms, client_type) },
                    { "day_of_week", yj_day_of_week(now_ms, client_type) },
                    { "next_day_at", next_yj_day_ms(now_ms, client_type) },
                } },
        { "wall", {
                      { "local_date", local_date(now_ms) },
                      { "local_minute", local_minute(now_ms) },
                      { "tz_offset_minutes", tz_offset_minutes(now_ms) },
                  } },
        { "entries", std::move(entries) },
        { "all_skipped", all_skipped },
    };
}

} // namespace maaweb::webui::schedule
