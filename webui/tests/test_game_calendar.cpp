#include "resources/stage_catalog.h"
#include "schedule/game_calendar.h"
#include "tasks/task_registry.h"

#include <doctest/doctest.h>

#include <chrono>
#include <ctime>

namespace {

namespace schedule = maaweb::webui::schedule;
namespace resources = maaweb::webui::resources;
namespace tasks = maaweb::webui::tasks;
using namespace std::chrono;

constexpr std::int64_t epoch_ms(sys_time<milliseconds> instant)
{
    return instant.time_since_epoch().count();
}

TEST_CASE("游戏历：各客户端在固定时区 04:00 换日，关卡与任务区服一致")
{
    constexpr struct {
        const char* client;
        const char* server;
        int offset;
    } cases[] = {
        { "Official", "CN", 8 },
        { "Bilibili", "CN", 8 },
        { "txwy", "ZH_TW", 8 },
        { "YoStarJP", "JP", 9 },
        { "YoStarKR", "KR", 9 },
        { "YoStarEN", "US", -7 },
        { "unknown", "CN", 8 },
        { "", "CN", 8 },
    };
    for (const auto& [client, server, offset] : cases) {
        CAPTURE(client);
        CHECK(schedule::client_utc_offset_hours(client) == offset);
        CHECK(schedule::server_for_client_type(client) == server);

        const auto monday = sys_days { 2027y / January / 4 } + 4h - hours { offset };
        const auto reset = epoch_ms(monday);
        CHECK(schedule::yj_day_of_week(reset - 1, client) == 7);
        CHECK(schedule::yj_day_of_week(reset, client) == 1);
        CHECK(schedule::yj_week_key(reset - 1, client) == "2026-W53");
        CHECK(schedule::yj_week_key(reset, client) == "2027-W01");
        CHECK(schedule::next_yj_day_ms(reset - 1, client) == reset);
        CHECK(schedule::next_yj_day_ms(reset, client) == epoch_ms(monday + 24h));

        resources::StageCatalog catalog({ }, [&] { return client; }, [&] { return reset; });
        CHECK(catalog.snapshot().at("server") == server);
        for (auto type : { "Fight", "Recruit" }) {
            auto params = nlohmann::json::object();
            tasks::apply_derived_task_params(type, params, client);
            CHECK(params.at("server") == server);
        }
    }
}

TEST_CASE("游戏历：epoch 前的日序号向下取整")
{
    constexpr auto reset = epoch_ms(sys_days { 1970y / January / 1 } - 4h);
    CHECK(schedule::yj_day_index(reset - 1, "Official") == -1);
    CHECK(schedule::yj_day_index(reset, "Official") == 0);
    CHECK(schedule::yj_day_of_week(reset - 1, "Official") == 3);
    CHECK(schedule::yj_date_key(reset - 1, "Official") == "1969-12-31");
    CHECK(schedule::next_yj_day_ms(reset - 1, "Official") == reset);
}

TEST_CASE("游戏历：闰日换月与跨年 ISO 周")
{
    constexpr auto march = epoch_ms(sys_days { 2024y / March / 1 } + 11h);
    CHECK(schedule::yj_date_key(march - 1, "YoStarEN") == "2024-02-29");
    CHECK(schedule::yj_month_key(march - 1, "YoStarEN") == "2024-02");
    CHECK(schedule::yj_date_key(march, "YoStarEN") == "2024-03-01");
    CHECK(schedule::yj_month_key(march, "YoStarEN") == "2024-03");

    constexpr auto december = epoch_ms(sys_days { 2024y / December / 30 });
    CHECK(schedule::yj_week_key(december, "Official") == "2025-W01");
    constexpr auto january = epoch_ms(sys_days { 2027y / January / 2 } + 1h + 30min);
    CHECK(schedule::yj_date_key(january, "Official") == "2027-01-02");
    CHECK(schedule::yj_day_of_week(january, "Official") == 6);
    CHECK(schedule::yj_week_key(january, "Official") == "2026-W53");
}

TEST_CASE("墙钟：本地午夜前后与冬夏 UTC 偏移按给定时刻计算")
{
    for (int m : { 1, 7 }) {
        CAPTURE(m);
        std::tm local { };
        local.tm_year = 2027 - 1900;
        local.tm_mon = m - 1;
        local.tm_mday = 2;
        local.tm_isdst = -1;
        const auto midnight = std::mktime(&local);
        REQUIRE(midnight != -1);
        const auto at = static_cast<std::int64_t>(midnight) * 1000;
        const auto utc = epoch_ms(sys_days { 2027y / m / 2 });
        CHECK(schedule::local_date(at - 1) == (m == 1 ? "2027-01-01" : "2027-07-01"));
        CHECK(schedule::local_date(at) == (m == 1 ? "2027-01-02" : "2027-07-02"));
        CHECK(schedule::local_minute(at - 1) == 1439);
        CHECK(schedule::local_minute(at) == 0);
        CHECK(schedule::tz_offset_minutes(at) == (utc - at) / 60'000);
    }
}

} // namespace
