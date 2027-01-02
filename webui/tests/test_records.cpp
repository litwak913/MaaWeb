#include "config/config_store.h"
#include "schedule/game_calendar.h"
#include "schedule/records.h"
#include "tasks/entry_decision.h"
#include "tasks/queue_control.h"
#include "test_util.h"

#include <doctest/doctest.h>

#include <chrono>
#include <limits>

namespace {

namespace cfg = maaweb::webui::config;
namespace schedule = maaweb::webui::schedule;
namespace tasks = maaweb::webui::tasks;
using maaweb::test::read_text;
using maaweb::test::TempDir;
using namespace std::chrono;
using Json = nlohmann::json;
using Period = schedule::RecordPeriod;
using schedule::make_record;
using schedule::record_due;
using schedule::task_records;

constexpr std::int64_t epoch_ms(sys_time<milliseconds> when)
{
    return when.time_since_epoch().count();
}

constexpr auto january = epoch_ms(sys_days { 2027y / January / 1 } - 4h);
constexpr auto february = epoch_ms(sys_days { 2027y / February / 1 } - 4h);

TEST_CASE("执行记录：客户端游戏历 04:00 换日、跨年换月、ISO 周与客户端隔离")
{
    const auto day = make_record(Period::Day, january - 1, "Official");
    CHECK(day == Json { { "client_type", "Official" }, { "yj_day", "2026-12-31" }, { "at_ms", january - 1 } });
    CHECK_FALSE(record_due(day, Period::Day, january - 1, "Official"));
    CHECK(record_due(day, Period::Day, january - 1, "Bilibili"));
    CHECK(record_due(day, Period::Day, january, "Official"));
    CHECK(record_due(day, Period::Month, january - 1, "Official"));

    const auto month = make_record(Period::Month, january, "Official");
    CHECK(month.at("yj_month") == "2027-01");
    CHECK_FALSE(record_due(month, Period::Month, february - 1, "Official"));
    CHECK(record_due(month, Period::Month, february, "Official"));
    CHECK(schedule::next_yj_month_ms(january - 1, "Official") == january);
    CHECK(schedule::next_yj_month_ms(january, "Official") == february);
    const auto leap = epoch_ms(sys_days { 2024y / March / 1 } + 11h);
    CHECK(schedule::next_yj_month_ms(leap - 1, "YoStarEN") == leap);
    CHECK(record_due(make_record(Period::Day, leap - 1, "YoStarEN"), Period::Day, leap, "YoStarEN"));

    const auto monday = epoch_ms(sys_days { 2027y / January / 4 } + 11h);
    const auto week = make_record(Period::IsoWeek, january, "YoStarEN");
    CHECK(week.at("iso_week") == "2026-W53");
    CHECK_FALSE(record_due(week, Period::IsoWeek, monday - 1, "YoStarEN"));
    CHECK(record_due(week, Period::IsoWeek, monday, "YoStarEN"));
}

TEST_CASE("执行记录：缺失和损坏均视为未完成，审计时间不代替游戏历键")
{
    auto record = make_record(Period::Day, january, "Official");
    record["at_ms"] = 1;
    CHECK_FALSE(record_due(record, Period::Day, january, "Official"));
    const auto due = [&](const Json& value) { return record_due(value, Period::Day, january, "Official"); };
    CHECK(due(nullptr));
    CHECK(due(Json::array()));
    CHECK(due("bad"));
    for (const auto* field : { "client_type", "yj_day", "at_ms" }) {
        auto invalid = record;
        invalid.erase(field);
        CHECK(due(invalid));
        invalid[field] = nullptr;
        CHECK(due(invalid));
    }
    for (const auto& at : Json::array({ false, -1, 1.5, "1", std::numeric_limits<std::uint64_t>::max() })) {
        auto invalid = record;
        invalid["at_ms"] = at;
        CHECK(due(invalid));
    }
    for (const auto* key : { "2027-02-29", "2099-13-01", "2027-1-01", "2027-01-00", "bad" }) {
        auto invalid = record;
        invalid["yj_day"] = key;
        CHECK(due(invalid));
    }
    record["iso_week"] = "2026-W53";
    CHECK(due(record));
    record.erase("yj_day");
    record["iso_week"] = "2027-W53";
    CHECK(record_due(record, Period::IsoWeek, january, "Official"));
    record.erase("iso_week");
    record["yj_month"] = "2027-13";
    CHECK(record_due(record, Period::Month, january, "Official"));
}

TEST_CASE("执行记录：部分更新按条目合并、滚动备份、失败不改变内存，整份旧快照无法覆盖")
{
    TempDir tmp;
    const auto file = tmp.path / "maaweb.json";
    cfg::ConfigStore store(file);
    REQUIRE(store.load_and_init().ok);
    auto doc = store.document();
    doc["future"] = 7;
    doc["task_queue"] = Json::parse(R"([
        {"type":"Mall","gui":{"mall":{"future":42,"records":{"fake":123}}}},
        {"type":"Award","gui":{"award":{"records":false}}},
        {"type":"Other","gui":{"other":{"records":"raw"}}}
    ])");
    const tasks::ConfigUpdate update(doc);
    REQUIRE(update.apply(store).ok);
    const auto before = store.document();
    CHECK(before.at("task_queue").at(0).at("gui").at("mall") == Json { { "future", 42 } });
    CHECK_FALSE(before.at("task_queue").at(1).contains("gui"));

    const auto day = make_record(Period::Day, january, "Official");
    const auto month = make_record(Period::Month, january, "Official");
    const Json credit = { { "credit_fight", day } };
    const Json visits = { { "visit_friends", day } };
    REQUIRE(store.apply_task_records(0, credit));
    CHECK(Json::parse(read_text(tmp.path / "maaweb.json.bak")) == before);
    REQUIRE(store.apply_task_records(0, visits));
    REQUIRE(store.apply_task_records(1, { { "yellow", month }, { "green", month }, { "red", month } }));
    const auto saved = store.document();
    CHECK(saved.at("future") == 7);
    CHECK(saved["task_queue"][0]["gui"]["mall"]["future"] == 42);
    CHECK(task_records(saved["task_queue"][0]) == Json { { "credit_fight", day }, { "visit_friends", day } });
    CHECK(task_records(saved["task_queue"][1]).size() == 3);
    CHECK(Json::parse(read_text(file)) == saved);

    CHECK_FALSE(store.apply_task_records(3, credit));
    CHECK_FALSE(store.apply_task_records(2, credit));
    CHECK_FALSE(store.apply_task_records(1, credit));
    CHECK_FALSE(store.apply_task_records(0, { { "credit_fight", month } }));
    CHECK_FALSE(store.apply_task_records(0, { { "credit_fight", make_record(Period::Day, january, "txwy") } }));
    CHECK_FALSE(store.apply_task_records(0, { { "visit_friends", day }, { "unrelated", day } }));
    CHECK_FALSE(store.apply_task_records(0, nullptr));
    CHECK(store.document() == saved);

    // update 在记录写入之前就已通过预检。
    REQUIRE(update.apply(store).saved == saved);
    REQUIRE(store.apply_task_queue(before.at("task_queue")).saved == saved.at("task_queue"));
    cfg::ConfigStore reopened(file);
    REQUIRE(reopened.load_and_init().ok);
    CHECK(reopened.document() == saved);

    SUBCASE("导入不携带外部记录，也不继承本地记录")
    {
        const tasks::ConfigUpdate imported(saved);
        REQUIRE(imported.apply_import(store).ok);
        CHECK(store.document() == before);
        CHECK(Json::parse(read_text(file)) == before);
        CHECK(store.document()["task_queue"][2]["gui"]["other"]["records"] == "raw");
    }
    SUBCASE("切换商店开关保留记录，只清除购买目标有变化的商店")
    {
        auto queue = saved.at("task_queue");
        auto& gui = queue[1]["gui"]["award"];
        gui["green_ticket_store"] = true;
        gui["green_ticket_floor1"] = true;
        gui["yellow_ticket_store"] = true;
        REQUIRE(store.apply_task_queue(queue).ok);
        CHECK(task_records(store.document()["task_queue"][1]).size() == 3);
        gui["green_ticket_floor2_recruitment_permit"] = false;
        REQUIRE(store.apply_task_queue(queue).ok);
        CHECK(task_records(store.document()["task_queue"][1]) == Json { { "yellow", month }, { "red", month } });
        gui["yellow_ticket_module_data_block"] = false;
        doc["task_queue"] = queue;
        REQUIRE(tasks::ConfigUpdate(doc).apply(store).ok);
        CHECK(task_records(store.document()["task_queue"][1]) == Json { { "red", month } });
    }
    SUBCASE("写盘失败时保留内存快照")
    {
        std::filesystem::rename(file, tmp.path / "previous.json");
        std::filesystem::create_directory(file);
        CHECK_FALSE(store.apply_task_records(0, { { "credit_fight", make_record(Period::Day, february, "Official") } }));
        CHECK(store.document() == saved);
    }
}

TEST_CASE("执行记录：每日和月度门控只改下发参数，缺省参数也受锁定")
{
    auto queue = Json::parse(R"([
        {"type":"Mall","enabled":true,"params":{"credit_fight":true,"shopping":true}},
        {"type":"Award","enabled":true,"params":{"mail":true,"red_ticket_module_data_block":true},
         "gui":{"award":{"green_ticket_store":true,"yellow_ticket_store":true,"red_ticket_store":true,
                         "yellow_ticket_headhunting_permit":false}}}
    ])");
    const auto day = make_record(Period::Day, january, "Official");
    const auto month = make_record(Period::Month, january, "Official");
    queue[0]["gui"]["mall"]["records"] = { { "credit_fight", day }, { "visit_friends", day } };
    queue[1]["gui"]["award"]["records"] = { { "green", month }, { "red", month } };
    const auto evaluate = [&](std::int64_t now, const char* client = "Official") {
        return tasks::evaluate_selection(queue, { }, { { "now", now }, { "client_type", client } }, { });
    };
    const auto first = evaluate(january);
    CHECK(first.at(0).overrides == Json { { "credit_fight", false } });
    CHECK(first.at(0).next_due_at == schedule::next_yj_day_ms(january, "Official"));
    CHECK(first.at(0).note.find("credit_fight") != std::string::npos);
    CHECK(first.at(1).next_due_at == february);
    CHECK(first.at(1).note.find("green") != std::string::npos);
    CHECK(first.at(1).overrides == Json::parse(R"({
        "green_ticket_floor1":false,"green_ticket_floor2_headhunting_permit":false,
        "green_ticket_floor2_recruitment_permit":false,"yellow_ticket_headhunting_permit":false,
        "yellow_ticket_module_data_block":true,"red_ticket_module_data_block":false
    })"));
    for (const auto& [index, decision] : first) {
        CHECK(decision.skip.empty());
        CHECK(decision.accepts(queue.at(index)));
        for (const auto& [key, _] : decision.overrides.items()) {
            CHECK(decision.locked.at("params").contains(key));
            auto edited = queue.at(index);
            edited["params"][key] = !edited.at("params").value(key, false);
            CHECK_FALSE(decision.accepts(edited));
        }
    }

    queue[0]["gui"]["mall"]["visit_friends_once_a_day"] = true;
    queue[0]["gui"]["mall"]["credit_fight_once_a_day"] = false;
    const auto mall = evaluate(january).at(0);
    CHECK(mall.overrides == Json { { "visit_friends", false } });
    CHECK(mall.accepts(queue[0]));
    CHECK(evaluate(january + 86'400'000).at(0).overrides.empty());
    CHECK(evaluate(january, "Bilibili").at(0).overrides.empty());
    CHECK(evaluate(january, "Bilibili").at(1).overrides.at("green_ticket_floor1") == true);
    const auto next = evaluate(february).at(1);
    CHECK(next.overrides.at("green_ticket_floor1") == true);
    CHECK(next.overrides.at("green_ticket_floor2_recruitment_permit") == true);
    CHECK(next.overrides.at("red_ticket_module_data_block") == true);
    CHECK(next.note.empty());

    queue[1]["gui"]["award"]["green_ticket_floor1"] = false;
    queue[1]["gui"]["award"]["red_ticket_store"] = false;
    const auto disabled = evaluate(february).at(1);
    CHECK(disabled.overrides.at("green_ticket_floor2_headhunting_permit") == false);
    CHECK(disabled.overrides.at("green_ticket_floor2_recruitment_permit") == false);
    CHECK(disabled.overrides.at("red_ticket_module_data_block") == false);
    queue[1].erase("gui");
    CHECK(evaluate(february).at(1).overrides.at("red_ticket_module_data_block") == false);
    queue[1]["params"].erase("red_ticket_module_data_block");
    const auto plain = evaluate(february).at(1);
    CHECK(plain.overrides.empty());
    CHECK(plain.accepts(queue[1]));
    queue[1]["params"]["yellow_ticket_module_data_block"] = true;
    CHECK_FALSE(plain.accepts(queue[1]));
}
} // namespace

TEST_CASE("执行记录：迟到写回拒绝删除、替换、导入与客户端不匹配，按商店校验目标版本")
{
    TempDir tmp;
    const auto file = tmp.path / "maaweb.json";
    cfg::ConfigStore store(file);
    REQUIRE(store.load_and_init().ok);
    auto doc = store.document();
    doc["task_queue"] = Json::parse(R"([{"type":"Award"},{"type":"Award"}])");
    REQUIRE(tasks::ConfigUpdate(doc).apply(store).ok);
    const auto [original, ids] = store.snapshot_for_start();
    const auto month = make_record(Period::Month, january, "Official");
    const Json patch = { { "green", month }, { "yellow", month }, { "red", month } };
    auto queue = original.at("task_queue");
    SUBCASE("删除后同类型条目移入原下标")
    {
        const Json sources = { 1 };
        REQUIRE(store.apply_task_queue(Json::array({ queue[1] }), &sources).ok);
    }
    SUBCASE("删除再新建相同的任务")
    {
        REQUIRE(store.apply_task_queue(Json::array()).ok);
        REQUIRE(store.apply_task_queue(queue).ok);
    }
    SUBCASE("相同配置重新导入") { REQUIRE(tasks::ConfigUpdate(original).apply_import(store).ok); }
    SUBCASE("切换客户端")
    {
        doc["game"]["client_type"] = "YoStarEN";
        REQUIRE(tasks::ConfigUpdate(doc).apply(store).ok);
    }
    SUBCASE("普通保存和总开关沿用标识，绿票目标来回切换后旧事件只可写黄票和红票")
    {
        auto& prefs = queue[0]["gui"]["award"];
        prefs["yellow_ticket_store"] = true;
        prefs["green_ticket_floor1"] = true;
        REQUIRE(store.apply_task_queue(queue).ok);
        CHECK(store.snapshot_for_start().record_ids == ids);
        prefs["green_ticket_floor1"] = false;
        REQUIRE(store.apply_task_queue(queue).ok);
        REQUIRE(tasks::ConfigUpdate(original).apply(store).ok);
        REQUIRE(store.apply_task_records(0, patch, ids[0]));
        CHECK(task_records(store.document()["task_queue"][0]) == Json { { "yellow", month }, { "red", month } });

        doc["task_queue"][0]["gui"]["award"]["yellow_ticket_module_data_block"] = false;
        REQUIRE(tasks::ConfigUpdate(doc).apply(store).ok);
        REQUIRE(store.apply_task_records(0, patch, ids[0]));
        CHECK(task_records(store.document()["task_queue"][0]) == Json { { "red", month } });
        CHECK(store.snapshot_for_start().record_ids[1] == ids[1]);
        return;
    }
    SUBCASE("写盘失败不能提前作废标识")
    {
        queue[0]["gui"]["award"]["green_ticket_floor1"] = false;
        std::filesystem::rename(file, tmp.path / "previous.json");
        std::filesystem::create_directory(file);
        CHECK_FALSE(store.apply_task_queue(queue).ok);
        CHECK(store.snapshot_for_start().record_ids == ids);
        return;
    }

    const auto before = store.document();
    CHECK_FALSE(store.apply_task_records(0, patch, ids[0]));
    CHECK(store.document() == before);
    CHECK(Json::parse(read_text(file)) == before);
}
