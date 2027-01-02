#include "schedule/game_calendar.h"

#include <chrono>
#include <ctime>
#include <format>
#include <stdexcept>

namespace maaweb::webui::schedule {

using namespace std::chrono;

namespace {

    struct ClientRegion {
        std::string_view server;
        int utc_offset_hours;
    };

    ClientRegion client_region(std::string_view client_type)
    {
        if (client_type == "YoStarEN")
            return { "US", -7 };
        if (client_type == "YoStarJP")
            return { "JP", 9 };
        if (client_type == "YoStarKR")
            return { "KR", 9 };
        if (client_type == "txwy")
            return { "ZH_TW", 8 };
        return { "CN", 8 }; // Official / Bilibili / 未知
    }

    hours yj_shift(std::string_view client_type)
    {
        return hours { client_utc_offset_hours(client_type) - 4 };
    }

    sys_days yj_day(std::int64_t now_ms, std::string_view client_type)
    {
        return floor<days>(sys_time<milliseconds> { milliseconds { now_ms } } + yj_shift(client_type));
    }

    local_time<minutes> wall_time(std::int64_t now_ms)
    {
        const std::time_t timestamp = floor<seconds>(milliseconds { now_ms }).count();
        std::tm local { };
#ifdef _WIN32
        if (::localtime_s(&local, &timestamp) != 0) {
#else
        if (::localtime_r(&timestamp, &local) == nullptr) {
#endif
            throw std::out_of_range("时间戳超出本机墙钟范围");
        }
        const local_days date { year { local.tm_year + 1900 } / (local.tm_mon + 1) / local.tm_mday };
        return date + hours { local.tm_hour } + minutes { local.tm_min };
    }

} // namespace

std::string_view server_for_client_type(std::string_view client_type)
{
    return client_region(client_type).server;
}

int client_utc_offset_hours(std::string_view client_type)
{
    return client_region(client_type).utc_offset_hours;
}

std::int64_t yj_day_index(std::int64_t now_ms, std::string_view client_type)
{
    return yj_day(now_ms, client_type).time_since_epoch().count();
}

int yj_day_of_week(std::int64_t now_ms, std::string_view client_type)
{
    return static_cast<int>(weekday { yj_day(now_ms, client_type) }.iso_encoding());
}

std::string yj_date_key(std::int64_t now_ms, std::string_view client_type)
{
    return std::format("{:%F}", yj_day(now_ms, client_type));
}

std::string yj_week_key(std::int64_t now_ms, std::string_view client_type)
{
    return std::format("{:%G-W%V}", yj_day(now_ms, client_type));
}

std::string yj_month_key(std::int64_t now_ms, std::string_view client_type)
{
    return std::format("{:%Y-%m}", yj_day(now_ms, client_type));
}

std::int64_t next_yj_day_ms(std::int64_t now_ms, std::string_view client_type)
{
    const auto next = yj_day(now_ms, client_type) + days { 1 } - yj_shift(client_type);
    return duration_cast<milliseconds>(next.time_since_epoch()).count();
}

std::int64_t next_yj_month_ms(std::int64_t now_ms, std::string_view client_type)
{
    const year_month_day today { yj_day(now_ms, client_type) };
    const auto first = today.year() / today.month() / 1 + months { 1 };
    const auto next = sys_days { first } - yj_shift(client_type);
    return duration_cast<milliseconds>(next.time_since_epoch()).count();
}

std::string local_date(std::int64_t now_ms)
{
    return std::format("{:%F}", floor<days>(wall_time(now_ms)));
}

int local_minute(std::int64_t now_ms)
{
    const auto wall = wall_time(now_ms);
    return static_cast<int>((wall - floor<days>(wall)).count());
}

int tz_offset_minutes(std::int64_t now_ms)
{
    const auto utc = floor<minutes>(milliseconds { now_ms });
    return static_cast<int>((wall_time(now_ms).time_since_epoch() - utc).count());
}

std::optional<std::int64_t> next_local_minute_ms(std::int64_t now_ms, const LocalMinutes& starts)
{
    if (starts.none())
        return std::nullopt;
    // 一般在 24 小时内命中。春季跳时可能越过当天唯一的起点，须继续查到次日。
    const auto current = floor<minutes>(milliseconds { now_ms });
    for (auto t = current + minutes { 1 }; t <= current + days { 3 }; t += minutes { 1 }) {
        const auto ms = duration_cast<milliseconds>(t).count();
        if (starts.test(local_minute(ms)))
            return ms;
    }
    return std::nullopt;
}

} // namespace maaweb::webui::schedule
