#include "core/core_stub.h"
#include "schedule/game_calendar.h"
#include "tasks/entry_decision.h"
#include "tasks/queue_control.h"
#include "tasks/task_executor.h"
#include "tasks/task_run_tracker.h"

#include <doctest/doctest.h>

#include <chrono>
#include <ctime>
#include <vector>

namespace {

namespace core = maaweb::webui::core;
namespace tasks = maaweb::webui::tasks;
using Json = nlohmann::json;

TEST_CASE("EntryDecision：按选区请求资源，保留原下标、跳过原因与级别")
{
    using namespace std::chrono;
    // 美服周日，下一游戏日从 UTC 周一 11:00 开始。
    const sys_time<milliseconds> reset = sys_days { 2027y / January / 4 } + 11h;
    const auto monday = reset.time_since_epoch().count();
    const Json catalog = {
        { "now", monday - 1 }, { "client_type", "YoStarEN" }, { "day_of_week", 7 },
        { "stages", Json::array() }, { "activities", Json::array() },
    };
    const Json queue = Json::parse(R"([
        {"type":"Fight","enabled":false,"params":{},"gui":{"fight":{"inventory_target":{"id":"30013","count":10}}}},
        {"type":"Fight","enabled":true,"params":{},"gui":{"fight":{"use_weekly_schedule":true,"weekly_schedule":[3,1]}}},
        {"type":"Fight","enabled":true,"params":{"stage":"ZZ-1"}},
        {"type":"Award","enabled":true,"params":{}}
    ])");
    tasks::StartSelection selection;
    CHECK(tasks::decision_needs(queue, selection).catalog);
    CHECK_FALSE(tasks::decision_needs(queue, selection).depot);
    const auto all = tasks::evaluate_selection(queue, selection, catalog, Json::object());
    REQUIRE(all.size() == 3);
    CHECK_FALSE(all.contains(0));
    CHECK(all.at(1).skip == "fight_skipped_weekly_schedule");
    CHECK(all.at(1).level == "info");
    CHECK(all.at(1).next_due_at == monday);
    CHECK(all.at(2).skip == "fight_skipped_no_open_stage");
    CHECK(all.at(2).level == "info");
    CHECK(all.at(3).skip.empty());
    CHECK(all.at(3).overrides == Json::object());
    CHECK(all.at(3).locked == Json::object());
    CHECK_FALSE(all.at(3).next_due_at);
    CHECK_FALSE(all.at(3).next_change_at);
    CHECK(all.at(3).note.empty());

    selection = { tasks::StartSelectionKind::FromHere, 3 };
    CHECK_FALSE(tasks::decision_needs(queue, selection).catalog);
    const auto tail = tasks::evaluate_selection(queue, selection, {}, {});
    REQUIRE(tail.size() == 1);
    CHECK(tail.contains(3));

    selection = { tasks::StartSelectionKind::Once, 0 };
    CHECK(tasks::decision_needs(queue, selection).depot);
    const auto unavailable = tasks::evaluate_selection(queue, selection, catalog, Json::object());
    REQUIRE(unavailable.size() == 1);
    CHECK(unavailable.at(0).skip == "fight_inventory_unavailable");
    CHECK(unavailable.at(0).level == "warning");
    const Json depot = { { "available", true }, { "items", { { "30013", 10 } } } };
    const auto enough = tasks::evaluate_selection(queue, selection, catalog, depot);
    CHECK(enough.at(0).skip == "fight_inventory_enough");
    CHECK(enough.at(0).level == "info");
}

TEST_CASE("EntryDecision：基建按客户端游戏日排班，跨 04:00 重新评估并只锁定排班输入")
{
    using namespace std::chrono;
    const sys_time<milliseconds> reset = sys_days { 2027y / January / 4 } + 11h;
    const auto monday = reset.time_since_epoch().count();
    const Json queue = Json::parse(R"([
        {"type":"Infrast","enabled":true,"params":{"facility":["Mfg"]},
         "gui":{"infrast":{"use_weekly_schedule":true,"weekly_schedule":[3,1]}}},
        {"type":"Infrast","enabled":true,"params":{"facility":["Mfg"],"mode":20000},
         "gui":{"infrast":{"use_weekly_schedule":true,"weekly_schedule":[7]}}},
        {"type":"Infrast","enabled":true,"params":{"facility":["Mfg"],"mode":10000,"filename":"missing"},
         "gui":{"infrast":{"use_weekly_schedule":true,"weekly_schedule":[]}}},
        {"type":"Infrast","enabled":true,"params":{"facility":["Mfg"]},
         "gui":{"infrast":{"use_weekly_schedule":true}}},
        {"type":"Infrast","enabled":true,"params":{"facility":["Mfg"]},
         "gui":{"infrast":{"use_weekly_schedule":false,"weekly_schedule":[]}}},
        {"type":"Infrast","enabled":true,"params":{"facility":["Mfg"]}}
    ])");
    const auto needs = tasks::decision_needs(queue, { });
    CHECK_FALSE(needs.catalog);
    CHECK_FALSE(needs.depot);
    CHECK(needs.infrast);
    CHECK_FALSE(tasks::decision_needs(queue, { tasks::StartSelectionKind::Once, 1 }).infrast);
    const auto evaluate = [&](std::int64_t now, std::string_view client) {
        const Json calendar = { { "now", now }, { "client_type", client },
            { "day_of_week", maaweb::webui::schedule::yj_day_of_week(now, client) } };
        return tasks::evaluate_selection(queue, { }, calendar, { });
    };
    const auto before = evaluate(monday - 1, "YoStarEN");
    CHECK(before.at(0).skip == "infrast_skipped_weekly_schedule");
    CHECK(before.at(0).next_due_at == monday);
    CHECK(before.at(1).skip.empty());
    CHECK(before.at(1).next_due_at == (reset + days { 6 }).time_since_epoch().count());
    CHECK(before.at(2).skip == "infrast_skipped_weekly_schedule");
    CHECK_FALSE(before.at(2).next_due_at);
    CHECK(before.at(3).skip.empty());
    CHECK(before.at(3).next_due_at == monday);
    for (const auto i : { 4, 5 }) {
        CHECK(before.at(i).skip.empty());
        CHECK_FALSE(before.at(i).next_due_at);
    }
    CHECK(evaluate(monday - 1, "Official").at(0).skip.empty());
    const auto after = evaluate(monday, "YoStarEN");
    CHECK(after.at(1).skip == "infrast_skipped_weekly_schedule");
    const auto& run = after.at(0);
    CHECK(run.skip.empty());
    CHECK(run.next_due_at == (reset + days { 2 }).time_since_epoch().count());
    CHECK(run.overrides.empty());
    auto changed = queue.at(0);
    changed["gui"]["infrast"]["future"] = true;
    changed["params"]["threshold"] = 0.5;
    CHECK(run.accepts(changed));
    changed["gui"]["infrast"]["weekly_schedule"] = { 1 };
    CHECK_FALSE(run.accepts(changed));
    changed = queue.at(0);
    changed["gui"]["infrast"]["use_weekly_schedule"] = false;
    CHECK_FALSE(run.accepts(changed));
    CHECK_FALSE(after.at(5).accepts(queue.at(0)));
}

TEST_CASE("EntryDecision：基建按本机墙钟命中首个闭区间，下一起点按时间排序")
{
    const auto local_ms = [](int day, int hour, int minute) {
        std::tm date { };
        date.tm_year = 2027 - 1900;
        date.tm_mday = day;
        date.tm_hour = hour;
        date.tm_min = minute;
        date.tm_isdst = -1;
        return static_cast<std::int64_t>(std::mktime(&date)) * 1000;
    };
    const Json entry = Json::parse(R"({
        "type":"Infrast","enabled":true,
        "params":{"mode":10000,"filename":"builtin/test.json","plan_index":99},
        "gui":{"infrast":{"plan_auto":true}}
    })");
    const tasks::InfrastPlanResolver resolver = [](std::string_view, std::string&) {
        tasks::InfrastPlanTarget target { "builtin/test.json", "/test.json", 3 };
        target.plans.resize(3);
        target.plans[0].name = "默认班";
        target.plans[1].index = 1;
        target.plans[1].name = "早班";
        target.plans[1].period = { { "21:00", "21:00" }, { "08:00", "12:00" } };
        target.plans[2].index = 2;
        target.plans[2].name = "午班";
        target.plans[2].period = { { "12:00", "16:00" } };
        return target;
    };
    const auto evaluate = [&](std::int64_t now) {
        auto decision = tasks::resolve_infrast(entry, { { "now", now }, { "client_type", "YoStarEN" } });
        REQUIRE_FALSE(tasks::prepare_infrast_plan(entry, now, resolver, decision));
        CHECK(decision.skip.empty());
        CHECK_FALSE(decision.next_due_at);
        return decision;
    };
    const auto morning = evaluate(local_ms(2, 8, 0));
    CHECK(morning.overrides.at("plan_index") == 1);
    CHECK(morning.note == "早班 · 08:00–12:00");
    CHECK(morning.next_change_at == local_ms(2, 12, 0));
    CHECK(morning.level == "info");
    CHECK(evaluate(local_ms(2, 12, 1) - 1).overrides.at("plan_index") == 1);
    const auto afternoon = evaluate(local_ms(2, 12, 1));
    CHECK(afternoon.overrides.at("plan_index") == 2);
    CHECK(afternoon.next_change_at == local_ms(2, 21, 0));
    const auto evening = evaluate(local_ms(2, 21, 0));
    CHECK(evening.note == "早班 · 21:00–21:00");
    CHECK(evening.next_change_at == local_ms(3, 8, 0));
    const auto gap = evaluate(local_ms(2, 21, 1));
    CHECK(gap.overrides.at("plan_index") == 0);
    CHECK(gap.note == "默认班");
    CHECK(gap.level == "warning");
    CHECK(gap.warning == "infrast_plan_fallback");
    CHECK(gap.next_change_at == local_ms(3, 8, 0));
    CHECK(entry.at("params").at("plan_index") == 99);

    CHECK(morning.accepts(entry));
    for (const auto field : { "mode", "filename", "plan_index" }) {
        auto changed = entry;
        changed["params"].erase(field);
        CHECK_FALSE(morning.accepts(changed));
    }
    auto changed = entry;
    changed["gui"]["infrast"]["plan_auto"] = false;
    CHECK_FALSE(morning.accepts(changed));
    CHECK_FALSE(tasks::resolve_infrast(changed, { }).accepts(entry));
    for (const auto mode : { 0, 20000 }) {
        changed = entry;
        changed["params"]["mode"] = mode;
        auto decision = tasks::resolve_infrast(changed, { });
        CHECK_FALSE(tasks::prepare_infrast_plan(changed, local_ms(2, 8, 0), { }, decision));
        CHECK(decision.overrides.empty());
    }
}

TEST_CASE("EntryDecision：当前关保留空值或缺席，已过期的主关可显式回退")
{
    using namespace std::chrono;
    const sys_time<milliseconds> monday = sys_days { 2027y / January / 4 } - 4h;
    const Json queue = Json::parse(R"([
        {"type":"Fight","enabled":true,"params":{}},
        {"type":"Fight","enabled":true,"params":{"stage":""}},
        {"type":"Fight","enabled":true,"params":{"stage":"ZZ-1"},
         "gui":{"fight":{"stage_reset_mode":"current","use_weekly_schedule":true,"weekly_schedule":[1]}}}
    ])");
    const Json catalog = {
        { "now", monday.time_since_epoch().count() }, { "client_type", "Official" }, { "day_of_week", 1 },
        { "stages", Json::array({ { { "value", "ZZ-1" }, { "status", "expired" } } }) },
        { "activities", Json::array() },
    };
    const auto decisions = tasks::evaluate_selection(queue, {}, catalog, {});
    for (const auto& [index, decision] : decisions) {
        CHECK(decision.skip.empty());
        auto params = queue.at(index).at("params");
        decision.apply(params);
        if (index == 0)
            CHECK_FALSE(params.contains("stage"));
        else
            CHECK(params.at("stage") == "");
    }
    CHECK(decisions.at(2).next_due_at == (monday + days { 7 }).time_since_epoch().count());
}

TEST_CASE("EntryDecision：Fight 冻结备选关、库存差额、临时碎石与活动临期药下限")
{
    const Json queue = Json::parse(R"([{
        "type":"Fight","enabled":true,"params":{"stage":"CE","medicine":3,"medicine_expire_days":9},
        "gui":{"fight":{"use_optional_stage":true,"stage_plan":["CE","1-7"],
            "use_expire_medicine_for_activity":true,"inventory_target":{"id":"30013","count":100}}}
    }])");
    const Json catalog = Json::parse(R"({"day_of_week":1,"now":1000,
        "stages":[{"value":"CE","status":"closed_today"}],
        "activities":[{"status":"open","expire_at":172800999}]})");
    const Json depot = { { "available", true }, { "items", { { "30013", 36 } } } };
    const auto decisions = tasks::evaluate_selection(queue, {}, catalog, depot, { { 0, 2 } });
    const auto& decision = decisions.at(0);
    CHECK(decision.skip.empty());
    CHECK(decision.overrides == Json::parse(R"({"stage":"1-7","drops":{"30013":64},
        "stone":2,"medicine":999,"medicine_expire_days":9})"));
    auto changed = queue.at(0);
    changed["params"]["times"] = 4;
    changed["params"]["medicine_expire_days"] = 2;
    CHECK(decision.accepts(changed));
    auto live = changed.at("params");
    decision.apply(live);
    CHECK(live.at("medicine_expire_days") == 7);
    CHECK(live.at("times") == 4);
    CHECK(live.at("drops").at("30013") == 64);
    CHECK(live.at("stage") == "1-7");
    CHECK(live.at("medicine") == 999);
    CHECK(live.at("stone") == 2);
    changed["params"]["medicine"] = 4;
    CHECK_FALSE(decision.accepts(changed));
    changed = queue.at(0);
    changed["gui"]["fight"].erase("inventory_target");
    CHECK_FALSE(decision.accepts(changed));
    changed = queue.at(0);
    changed["gui"]["fight"]["use_weekly_schedule"] = true;
    CHECK_FALSE(decision.accepts(changed));
}

TEST_CASE("EntryDecision：非 Fight 的跳过与参数覆盖贯穿追加、热更新和回滚")
{
    struct Stub : core::CoreStub {
        using CoreStub::CoreStub;
        std::vector<Json> sent;
        bool cleared = false;
        bool connected() const override { return true; }
        bool clear_tasks() override
        {
            cleared = true;
            return true;
        }
        core::TaskId append_task(std::string_view, const Json& params) override
        {
            sent.push_back(params);
            return 17;
        }
        bool start() override { return true; }
        bool set_task_params(core::TaskId id, const Json& params) override
        {
            CHECK(id == 17);
            sent.push_back(params);
            return true;
        }
    } stub(core::CoreCallbacks { });
    tasks::TaskRunTracker tracker;
    const Json queue = Json::parse(R"([
        {"type":"Infrast","enabled":true,"params":{"mode":10000,"filename":"missing"}},
        {"type":"Mall","enabled":true,"params":{"credit_fight":true,"visit_friends":true}}
    ])");
    tasks::StartSelection selection;
    // 手动注入决策，验证编排层不依赖具体策略，跳过项也无需解析基建文件。
    selection.decisions[0].skip = "test_skip";
    selection.decisions[1].skip = "test_skip";
    const auto start = [&] { return tasks::start_task_queue(stub, queue, tracker, selection, "Official"); };
    CHECK(start().error == tasks::StartQueueError::NoRunnableTasks);
    CHECK_FALSE(stub.cleared);
    CHECK(stub.sent.empty());

    auto& gate = selection.decisions[1];
    gate.skip.clear();
    gate.overrides["credit_fight"] = false;
    gate.locked["params"]["credit_fight"] = true;
    REQUIRE(start().ok());
    CHECK_FALSE(tracker.active_task_id(0));
    CHECK(tracker.active_task_id(1) == 17);
    selection.decisions.clear();
    const auto& old_params = queue.at(1).at("params");
    Json changed = queue.at(1);
    changed["params"].erase("credit_fight");
    {
        tasks::LiveParamUpdates updates;
        const auto error = updates.apply_one(stub, tracker, 1, changed, old_params, "Official");
        REQUIRE(error);
        CHECK(error->kind == tasks::QueueControlError::Kind::TaskParamsRejected);
    }
    changed = queue.at(1);
    changed["params"]["visit_friends"] = false;
    {
        tasks::LiveParamUpdates updates;
        REQUIRE_FALSE(updates.apply_one(stub, tracker, 1, changed, old_params, "Official"));
        // 不 commit，模拟配置写入失败。
    }
    REQUIRE(stub.sent.size() == 3);
    CHECK(stub.sent[0] == Json { { "credit_fight", false }, { "visit_friends", true } });
    CHECK(stub.sent[1] == Json { { "credit_fight", false }, { "visit_friends", false } });
    CHECK(stub.sent[2] == stub.sent[0]);
    CHECK(old_params.at("credit_fight") == true);
}

} // namespace
