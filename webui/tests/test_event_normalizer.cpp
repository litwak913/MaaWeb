// 事件归一化契约测试：TaskChain*/SubTask*/AllTasksCompleted → 稳定语义负载、
// 精选 kind / 兜底 / 高频过滤、TaskRunTracker 状态与汇总、EventBus 集成、
// 以及 CoreStub 六链回放经归一化后的端到端事件序列。
#include "bus/event_bus.h"
#include "bus/event_normalizer.h"
#include "core/core_stub.h"
#include "tasks/task_run_tracker.h"
#include "test_util.h"

#include <doctest/doctest.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

namespace bus = maaweb::webui::bus;
namespace core = maaweb::webui::core;
namespace tasks = maaweb::webui::tasks;

using core::AsstMsg;

struct Harness {
    tasks::TaskRunTracker tracker;
    std::int64_t now = 1000;
    bus::EventNormalizer normalizer {
        std::bind_front(&tasks::TaskRunTracker::observe, &tracker), [this] { return now; }
    };

    bus::NormalizeOutput raw(AsstMsg msg, const nlohmann::json& details)
    {
        return normalizer({ static_cast<core::AsstMsgId>(msg), details.dump() });
    }

    bus::NormalizeOutput raw_string(AsstMsg msg, const std::string& details)
    {
        return normalizer({ static_cast<core::AsstMsgId>(msg), details });
    }
};

nlohmann::json chain_details(const char* chain, int id)
{
    return nlohmann::json {
        { "taskchain", chain },
        { "taskid", id },
        { "uuid", "DEVICE" },
    };
}

nlohmann::json subtask_details(const char* chain, int id, const char* subtask,
    const char* what, const nlohmann::json& details)
{
    nlohmann::json value = {
        { "taskchain", chain },
        { "taskid", id },
        { "class", "StubTask" },
        { "subtask", subtask },
        { "details", details },
    };
    if (what != nullptr) {
        value["what"] = what;
    }
    return value;
}

nlohmann::json process_details(const char* chain, int id, const char* task)
{
    return subtask_details(chain, id, "ProcessTask", nullptr,
        {
            { "task", task },
            { "exec_times", 1 },
        });
}

} // namespace

TEST_CASE("task_chain 归一化：action / ts / duration_ms / error_kind / extra")
{
    Harness h;

    h.now = 1000;
    auto out = h.raw(AsstMsg::TaskChainStart, chain_details("Fight", 1));
    REQUIRE(out.kind == bus::NormalizeKind::Event);
    CHECK(out.event.type == "task_chain");
    CHECK(out.event.payload.at("action") == "start");
    CHECK(out.event.payload.at("task_chain") == "Fight");
    CHECK(out.event.payload.at("task_id") == 1);
    CHECK(out.event.payload.at("ts") == 1000);
    CHECK_FALSE(out.event.payload.contains("duration_ms"));
    CHECK(h.tracker.current_chain() == "Fight");

    h.now = 1500;
    out = h.raw(AsstMsg::TaskChainCompleted, chain_details("Fight", 1));
    CHECK(out.event.payload.at("action") == "completed");
    CHECK(out.event.payload.at("duration_ms") == 500);
    CHECK_FALSE(h.tracker.current_chain().has_value());

    h.now = 2000;
    h.raw(AsstMsg::TaskChainStart, chain_details("Fight", 2));
    h.now = 2300;
    nlohmann::json error = chain_details("Fight", 2);
    error["details"] = { { "error", "OutOfMemory" } };
    out = h.raw(AsstMsg::TaskChainError, error);
    CHECK(out.event.payload.at("action") == "error");
    CHECK(out.event.payload.at("error_kind") == "OutOfMemory");
    CHECK(out.event.payload.at("duration_ms") == 300);
    CHECK_FALSE(h.tracker.current_chain().has_value());

    h.now = 2400;
    out = h.raw(AsstMsg::TaskChainExtraInfo,
        {
            { "what", "RoutingRestart" },
            { "uuid", "DEVICE" },
            { "why", "TooManyBattlesAhead" },
            { "node_cost", 30 },
        });
    CHECK(out.event.type == "task_chain");
    CHECK(out.event.payload.at("action") == "extra");
    CHECK(out.event.payload.at("what") == "RoutingRestart");
    CHECK(out.event.payload.at("why") == "TooManyBattlesAhead");
    CHECK(out.event.payload.at("params").at("node_cost") == 30);
    CHECK_FALSE(out.event.payload.at("params").contains("uuid"));
}

TEST_CASE("SubTaskExtraInfo 精选 kind：params 结构化、source 诊断、不重复带 details")
{
    Harness h;
    h.now = 1200;

    const auto stage_details = subtask_details("Fight", 2, "StageDropsTask", "StageDrops",
        {
            { "stars", 3 },
            { "cur_times", 2 },
            { "stats", nlohmann::json::array() },
            { "stage", { { "stageCode", "CE-6" } } },
        });
    auto out = h.raw(AsstMsg::SubTaskExtraInfo, stage_details);
    REQUIRE(out.kind == bus::NormalizeKind::Event);
    CHECK(out.event.type == "subtask");
    CHECK(out.event.payload.at("kind") == "stage_drops");
    CHECK(out.event.payload.at("level") == "info");
    CHECK(out.event.payload.at("task_chain") == "Fight");
    CHECK(out.event.payload.at("task_id") == 2);
    CHECK(out.event.payload.at("ts") == 1200);
    CHECK(out.event.payload.at("params") == stage_details.at("details"));
    CHECK(out.event.payload.at("source").at("msg") == "SubTaskExtraInfo");
    CHECK(out.event.payload.at("source").at("subtask") == "StageDropsTask");
    CHECK(out.event.payload.at("source").at("what") == "StageDrops");
    CHECK_FALSE(out.event.payload.contains("details"));

    out = h.raw(AsstMsg::SubTaskExtraInfo,
        subtask_details("Recruit", 3, "AutoRecruitTask", "RecruitResult",
            { { "level", 5 }, { "tags", nlohmann::json::array() } }));
    CHECK(out.event.payload.at("kind") == "recruit_result");
    CHECK(out.event.payload.at("level") == "success");

    out = h.raw(AsstMsg::SubTaskExtraInfo,
        subtask_details("Recruit", 3, "AutoRecruitTask", "RecruitResult",
            { { "level", 3 }, { "tags", nlohmann::json::array() } }));
    CHECK(out.event.payload.at("level") == "info");

    out = h.raw(AsstMsg::SubTaskExtraInfo,
        subtask_details("Infrast", 4, "InfrastProductionTask", "ProductIncorrect",
            { { "facility", "Trade" } }));
    CHECK(out.event.payload.at("kind") == "product_incorrect");
    CHECK(out.event.payload.at("level") == "error");

    out = h.raw(AsstMsg::SubTaskExtraInfo,
        subtask_details("Mall", 5, "CreditShoppingTask", "CreditFullOnlyBuyDiscount",
            { { "credit", 300 } }));
    CHECK(out.event.payload.at("kind") == "credit_full_only_buy_discount");
    CHECK(out.event.payload.at("params").at("credit") == 300);
}

TEST_CASE("SubTaskError 和 SubTaskExtraInfo 兜底仅收录非空字符串，单独保留原始 details")
{
    Harness h;
    auto raw = subtask_details("Custom", 7, "FutureTask", "FutureEvent",
        { { "why", "inner" }, { "items", { 1, 2 } } });
    raw["why"] = "outer";
    for (const auto msg : { AsstMsg::SubTaskError, AsstMsg::SubTaskExtraInfo }) {
        CAPTURE(core::asst_msg_name(msg));
        const bool error = msg == AsstMsg::SubTaskError;
        const auto out = h.raw(msg, raw);
        REQUIRE(out.kind == bus::NormalizeKind::Event);
        CHECK(out.event.type == "subtask");
        CHECK(out.event.payload.at("kind") == (error ? "subtask_error" : "core_event"));
        CHECK(out.event.payload.at("level") == (error ? "error" : "info"));
        CHECK(out.event.payload.at("params") == nlohmann::json {
            { "subtask", "FutureTask" }, { "what", "FutureEvent" }, { "why", "outer" } });
        CHECK(out.event.payload.at("details") == raw.at("details"));

        const auto empty = h.raw(msg, { { "subtask", "" }, { "what", "" }, { "why", "" } });
        CHECK(empty.event.payload.at("params") == nlohmann::json::object());
        CHECK(empty.event.payload.at("details") == nlohmann::json::object());

        const auto sparse = h.raw(msg, { { "subtask", "MysteryTask" }, { "why", 9 }, { "details", nullptr } });
        CHECK(sparse.event.payload.at("params") == nlohmann::json { { "subtask", "MysteryTask" } });
        CHECK(sparse.event.payload.at("details") == nlohmann::json::object());
    }
}

TEST_CASE("SubTaskError：精选错误保留结构化参数与原因")
{
    Harness h;

    nlohmann::json recruit_error = subtask_details("Recruit", 2, "AutoRecruitTask",
        "RecruitError", { { "refresh_limit", 3 } });
    recruit_error["why"] = "refresh count reached the limit";
    auto out = h.raw(AsstMsg::SubTaskError, recruit_error);
    REQUIRE(out.kind == bus::NormalizeKind::Event);
    CHECK(out.event.payload.at("kind") == "recruit_error");
    CHECK(out.event.payload.at("level") == "error");
    CHECK(out.event.payload.at("params").at("why") == "refresh count reached the limit");
    CHECK(out.event.payload.at("params").at("refresh_limit") == 3);
    CHECK_FALSE(out.event.payload.contains("details"));

    out = h.raw(AsstMsg::SubTaskError,
        subtask_details("Fight", 2, "ProcessTask", "UnknownTask",
            { { "tasks", nlohmann::json::array({ "Foo@Bar" }) } }));
    CHECK(out.event.payload.at("kind") == "unknown_task");
    CHECK(out.event.payload.at("params").at("tasks").at(0) == "Foo@Bar");

    out = h.raw(AsstMsg::SubTaskError,
        subtask_details("Fight", 2, "ReportToPenguinStats", nullptr, { { "code", 9 } }));
    CHECK(out.event.payload.at("kind") == "penguin_upload_skipped");
    CHECK(out.event.payload.at("level") == "warning");
    CHECK(out.event.payload.at("params") == nlohmann::json { { "code", 9 } });
    CHECK_FALSE(out.event.payload.contains("details"));
}

TEST_CASE("SubTaskError：ProcessTask 非 UnknownTask 探测失败过滤，Mall VisitBegin 例外告警")
{
    Harness h;

    // 对齐真实 SwitchTheme 翻页回调：what 缺省、details 为 {}、子任务名在外层 details.task
    nlohmann::json probe_error = process_details(
        "SwitchTheme", 2, "SwitchThemeByNameSelectTheme");
    probe_error["first"] = nlohmann::json::array({ "SwitchThemeByNameSelectTheme" });
    CHECK(h.raw(AsstMsg::SubTaskError, probe_error).kind == bus::NormalizeKind::Filtered);

    auto visit_error = process_details("Mall", 3, "VisitFriend");
    visit_error["first"] = nlohmann::json::array({ "VisitBegin" });
    auto out = h.raw(AsstMsg::SubTaskError, visit_error);
    REQUIRE(out.kind == bus::NormalizeKind::Event);
    CHECK(out.event.payload.at("kind") == "mall_visit_ignored");
    CHECK(out.event.payload.at("level") == "warning");

    auto mall_other = process_details("Mall", 3, "Shopping");
    mall_other["first"] = nlohmann::json::array({ "MallBegin" });
    CHECK(h.raw(AsstMsg::SubTaskError, mall_other).kind == bus::NormalizeKind::Filtered);

    // UnknownTask 仍保留精选错误（不被 ProcessTask 过滤误伤）
    auto unknown = subtask_details("Fight", 4, "ProcessTask", "UnknownTask",
        { { "tasks", nlohmann::json::array({ "MissingTask" }) } });
    out = h.raw(AsstMsg::SubTaskError, unknown);
    REQUIRE(out.kind == bus::NormalizeKind::Event);
    CHECK(out.event.payload.at("kind") == "unknown_task");
}

TEST_CASE("SwitchTheme：记录 SelectTheme 目标主题并输出结果日志")
{
    Harness h;

    auto select_done = process_details("SwitchTheme", 7, "SwitchThemeByNameSelectTheme");
    select_done["details"]["result"] = { { "text", "梦乡" } };
    CHECK(h.raw(AsstMsg::SubTaskCompleted, select_done).kind == bus::NormalizeKind::Filtered);

    auto out = h.raw(AsstMsg::SubTaskCompleted,
        process_details("SwitchTheme", 7, "SwitchThemeByNameConfirmTheme"));
    REQUIRE(out.kind == bus::NormalizeKind::Event);
    CHECK(out.event.payload.at("kind") == "switch_theme_succeeded");
    CHECK(out.event.payload.at("level") == "success");
    CHECK(out.event.payload.at("params").at("theme") == "梦乡");

    auto select2 = process_details("SwitchTheme", 8, "SwitchThemeByNameSelectTheme");
    select2["details"]["result"] = { { "text", "远山" } };
    h.raw(AsstMsg::SubTaskCompleted, select2);
    out = h.raw(AsstMsg::SubTaskCompleted,
        process_details("SwitchTheme", 8, "SwitchThemeByNameAlreadySet"));
    CHECK(out.event.payload.at("kind") == "switch_theme_already_set");
    CHECK(out.event.payload.at("level") == "success");
    CHECK(out.event.payload.at("params").at("theme") == "远山");

    out = h.raw(AsstMsg::SubTaskCompleted,
        process_details("SwitchTheme", 8, "SwitchThemeByNameLockedTheme"));
    CHECK(out.event.payload.at("kind") == "switch_theme_locked");
    CHECK(out.event.payload.at("level") == "error");
    CHECK(out.event.payload.at("params").at("theme") == "远山");

    nlohmann::json skipped = subtask_details(
        "SwitchTheme", 9, "SwitchThemeTask", "SwitchThemeSkipped", nlohmann::json::object());
    out = h.raw(AsstMsg::SubTaskExtraInfo, skipped);
    REQUIRE(out.kind == bus::NormalizeKind::Event);
    CHECK(out.event.payload.at("kind") == "switch_theme_skipped");
    CHECK(out.event.payload.at("level") == "info");

    nlohmann::json not_found = subtask_details(
        "SwitchTheme", 9, "SwitchThemeTask", "SwitchThemeNotFound", { { "theme", "不存在" } });
    out = h.raw(AsstMsg::SubTaskExtraInfo, not_found);
    REQUIRE(out.kind == bus::NormalizeKind::Event);
    CHECK(out.event.payload.at("kind") == "switch_theme_not_found");
    CHECK(out.event.payload.at("level") == "error");
    CHECK(out.event.payload.at("params").at("theme") == "不存在");
}

TEST_CASE("SwitchTheme：迟到的汇总保留本轮目标，无 ID 停止补齐当前链后清理目标")
{
    Harness h;
    h.tracker.register_active_tasks({ { 0, "SwitchTheme", 7, "pending" } });
    h.raw(AsstMsg::TaskChainStart, chain_details("SwitchTheme", 7));
    auto select = process_details("SwitchTheme", 7, "SwitchThemeByNameSelectTheme");
    select["details"]["result"] = { { "text", "梦乡" } };
    h.raw(AsstMsg::SubTaskCompleted, select);

    const auto confirm = process_details("SwitchTheme", 7, "SwitchThemeByNameConfirmTheme");
    CHECK(h.raw(AsstMsg::AllTasksCompleted, chain_details("Fight", 1)).kind
        == bus::NormalizeKind::Filtered);
    CHECK(h.raw(AsstMsg::SubTaskCompleted, confirm).event.payload.at("params").at("theme") == "梦乡");

    const auto stopped = h.raw(AsstMsg::TaskChainStopped, nlohmann::json::object());
    REQUIRE(stopped.event.payload.at("task_id") == 7);
    CHECK(h.raw(AsstMsg::SubTaskCompleted, confirm).event.payload.at("params").at("theme") == "");
}

TEST_CASE("ProcessTask 精选节点出日志，高频/未命中步骤过滤")
{
    Harness h;

    auto out = h.raw(AsstMsg::SubTaskStart, process_details("Fight", 1, "StartButton2"));
    REQUIRE(out.kind == bus::NormalizeKind::Event);
    CHECK(out.event.payload.at("kind") == "mission_started");
    CHECK(out.event.payload.at("params").at("task") == "StartButton2");

    out = h.raw(AsstMsg::SubTaskCompleted, process_details("Mall", 2, "StageDrops-Stars-3"));
    REQUIRE(out.kind == bus::NormalizeKind::Event);
    CHECK(out.event.payload.at("kind") == "credit_fight_completed");
    CHECK(out.event.payload.at("level") == "success");

    out = h.raw(AsstMsg::SubTaskCompleted, process_details("Infrast", 2, "UnlockClues"));
    REQUIRE(out.kind == bus::NormalizeKind::Event);
    CHECK(out.event.payload.at("kind") == "clue_exchange_unlocked");

    out = h.raw(AsstMsg::SubTaskStart, process_details("Fight", 1, "SomeNoise"));
    CHECK(out.kind == bus::NormalizeKind::Filtered);

    out = h.raw(AsstMsg::SubTaskStart, process_details("StartUp", 1, "OfflineConfirm"));
    CHECK(out.kind == bus::NormalizeKind::Filtered);

    out = h.raw(AsstMsg::SubTaskStopped, process_details("Fight", 1, "StartButton2"));
    CHECK(out.kind == bus::NormalizeKind::Filtered);

    out = h.raw(AsstMsg::SubTaskStart,
        subtask_details("Fight", 1, "NotProcessTask", nullptr, nlohmann::json::object()));
    CHECK(out.kind == bus::NormalizeKind::Filtered);
}

TEST_CASE("completed 汇总：duration_ms / chains 状态 / finished_tasks；stop 不发 completed")
{
    Harness h;

    h.now = 1000;
    h.raw(AsstMsg::TaskChainStart, chain_details("StartUp", 1));
    h.now = 1800;
    h.raw(AsstMsg::TaskChainCompleted, chain_details("StartUp", 1));

    h.now = 2000;
    h.raw(AsstMsg::TaskChainStart, chain_details("Fight", 2));
    h.now = 3500;
    h.raw(AsstMsg::TaskChainCompleted, chain_details("Fight", 2));

    h.now = 3600;
    nlohmann::json all = chain_details("Fight", 2);
    all["finished_tasks"] = nlohmann::json::array({ 1, 2 });
    auto out = h.raw(AsstMsg::AllTasksCompleted, all);
    REQUIRE(out.kind == bus::NormalizeKind::Event);
    CHECK(out.event.type == "completed");
    CHECK(out.event.payload.at("duration_ms") == 2600);
    CHECK(out.event.payload.at("finished_tasks") == nlohmann::json::array({ 1, 2 }));
    REQUIRE(out.event.payload.at("chains").size() == 2);
    CHECK(out.event.payload.at("chains")[0].at("task_chain") == "StartUp");
    CHECK(out.event.payload.at("chains")[0].at("status") == "completed");
    CHECK(out.event.payload.at("chains")[0].at("duration_ms") == 800);
    CHECK(out.event.payload.at("chains")[0].at("error_kind").is_null());
    CHECK(out.event.payload.at("chains")[1].at("task_chain") == "Fight");
    CHECK(out.event.payload.at("chains")[1].at("duration_ms") == 1500);
    CHECK_FALSE(h.tracker.current_chain().has_value());

    // Stop 路径：core 异常兜底空 payload 的 TaskChainStopped 也能补齐当前链并清理 run
    h.now = 5000;
    h.raw(AsstMsg::TaskChainStart, chain_details("Fight", 3));
    CHECK(h.tracker.current_chain() == "Fight");
    h.now = 5300;
    out = h.raw(AsstMsg::TaskChainStopped, nlohmann::json::object());
    CHECK(out.event.payload.at("action") == "stopped");
    CHECK(out.event.payload.at("task_chain") == "Fight");
    CHECK(out.event.payload.at("task_id") == 3);
    CHECK(out.event.payload.at("duration_ms") == 300);
    CHECK_FALSE(h.tracker.current_chain().has_value());

    // 下一轮重新从空 chains 开始（无残留）
    h.now = 6000;
    h.raw(AsstMsg::TaskChainStart, chain_details("Award", 4));
    h.now = 6100;
    h.raw(AsstMsg::TaskChainCompleted, chain_details("Award", 4));
    all = chain_details("Award", 4);
    all["finished_tasks"] = nlohmann::json::array({ 4 });
    out = h.raw(AsstMsg::AllTasksCompleted, all);
    CHECK(out.event.payload.at("duration_ms") == 100);
    REQUIRE(out.event.payload.at("chains").size() == 1);
    CHECK(out.event.payload.at("chains")[0].at("task_chain") == "Award");
}

TEST_CASE("TaskRunTracker 活动映射：登记、状态迁移、可热更新窗口、结束清理")
{
    tasks::TaskRunTracker tracker;
    tracker.register_active_tasks({
        { 0, "StartUp", 10, "pending" },
        { 2, "Fight", 11, "pending" },
    });
    CHECK(tracker.active_task_id(0) == 10);
    CHECK(tracker.active_task_id(1) == std::nullopt);
    CHECK(tracker.active_task_id(2) == 11);
    CHECK(tracker.active_tasks().size() == 2);

    nlohmann::json payload = {
        { "action", "start" }, { "task_id", 10 }, { "task_chain", "StartUp" }, { "ts", 100 }
    };
    REQUIRE(tracker.observe("task_chain", payload));
    CHECK(tracker.active_task_id(0) == 10);
    CHECK(tracker.active_tasks().at(0).status == "running");

    payload["action"] = "completed";
    payload["ts"] = 200;
    REQUIRE(tracker.observe("task_chain", payload));
    CHECK_FALSE(tracker.active_task_id(0).has_value()); // 已完成：只落盘
    CHECK(tracker.active_task_id(2) == 11); // 排队中仍可热更新
    CHECK(tracker.active_tasks().at(0).status == "completed");

    payload = { { "action", "start" }, { "task_id", 11 }, { "task_chain", "Fight" }, { "ts", 300 } };
    REQUIRE(tracker.observe("task_chain", payload));
    CHECK(tracker.active_task_id(2) == 11);
    CHECK(tracker.active_tasks().at(1).status == "running");

    // 手动 Stop 清理活动映射与状态
    payload["action"] = "stopped";
    payload["ts"] = 400;
    REQUIRE(tracker.observe("task_chain", payload));
    CHECK(tracker.active_tasks().empty());
    CHECK_FALSE(tracker.active_task_id(2).has_value());

    // AllTasksCompleted 同样清理
    tracker.register_active_tasks({ { 0, "Fight", 20, "pending" } });
    payload = { { "task_chain", "Fight" }, { "task_id", 20 },
        { "finished_tasks", nlohmann::json::array({ 20 }) }, { "ts", 500 } };
    REQUIRE(tracker.observe("completed", payload));
    CHECK(tracker.active_tasks().empty());
}

TEST_CASE("TaskRunTracker 轮次隔离：run B 登记后 run A 迟到 stopped/completed 不清 B 且不广播")
{
    Harness h;

    // run A 运行中（task_id 1）
    h.tracker.register_active_tasks({ { 0, "Fight", 1, "pending" } });
    REQUIRE(h.raw(AsstMsg::TaskChainStart, chain_details("Fight", 1)).kind
        == bus::NormalizeKind::Event);

    // core 已 running=false（HTTP 随即开启 run B），但 run A 终态尚未被 drain 消费：
    // register_active_tasks 原子清空上轮链状态并写入 run B 映射（task_id 10）
    h.tracker.register_active_tasks({
        { 0, "Fight", 10, "pending" },
        { 1, "Award", 11, "pending" },
    });
    CHECK_FALSE(h.tracker.current_chain().has_value());
    REQUIRE(h.tracker.active_tasks().size() == 2);

    // run A 的迟到 stopped / AllTasksCompleted / 空 {} stopped 一律 Filtered 且不动 run B
    CHECK(h.raw(AsstMsg::TaskChainStopped, chain_details("Fight", 1)).kind
        == bus::NormalizeKind::Filtered);
    nlohmann::json all = chain_details("Fight", 1);
    all["finished_tasks"] = nlohmann::json::array({ 1 });
    CHECK(h.raw(AsstMsg::AllTasksCompleted, all).kind == bus::NormalizeKind::Filtered);
    CHECK(h.raw(AsstMsg::TaskChainStopped, nlohmann::json::object()).kind
        == bus::NormalizeKind::Filtered);
    CHECK(h.tracker.active_tasks().size() == 2);
    CHECK(h.tracker.active_tasks().at(0).status == "pending");
    CHECK(h.tracker.active_task_id(0) == 10);
    CHECK(h.tracker.active_task_id(1) == 11);

    // run B 正常开跑后，非本轮 task_id 的 stopped 不回落篡改当前链
    REQUIRE(h.raw(AsstMsg::TaskChainStart, chain_details("Fight", 10)).kind
        == bus::NormalizeKind::Event);
    CHECK(h.tracker.current_chain() == "Fight");
    CHECK(h.raw(AsstMsg::TaskChainStopped, chain_details("Fight", 999)).kind
        == bus::NormalizeKind::Filtered);
    CHECK(h.tracker.current_chain() == "Fight");
    CHECK(h.tracker.active_tasks().size() == 2);

    // run B 自身的终态仍正常受理并清理
    CHECK(h.raw(AsstMsg::TaskChainStopped, chain_details("Fight", 10)).kind
        == bus::NormalizeKind::Event);
    CHECK(h.tracker.active_tasks().empty());
    CHECK_FALSE(h.tracker.current_chain().has_value());
}

TEST_CASE("connection/async_call 补 ts；unmapped 与 invalid 分派")
{
    Harness h;
    h.now = 777;

    auto out = h.raw(AsstMsg::ConnectionInfo,
        { { "what", "Connected" }, { "uuid", "U" }, { "why", "" } });
    REQUIRE(out.kind == bus::NormalizeKind::Event);
    CHECK(out.event.type == "connection");
    CHECK(out.event.payload.at("ts") == 777);
    CHECK(out.event.payload.at("what") == "Connected");

    out = h.raw(AsstMsg::AsyncCallInfo,
        { { "what", "Connect" }, { "async_call_id", 1 }, { "details", { { "ret", true } } } });
    REQUIRE(out.kind == bus::NormalizeKind::Event);
    CHECK(out.event.type == "async_call");
    CHECK(out.event.payload.at("ts") == 777);

    CHECK(h.raw_string(AsstMsg::InternalError, "{not-json").kind == bus::NormalizeKind::Unmapped);
    CHECK(h.raw_string(AsstMsg::ConnectionInfo, "{not-json").kind == bus::NormalizeKind::Invalid);
    CHECK(h.raw_string(AsstMsg::ConnectionInfo, "[]").kind == bus::NormalizeKind::Invalid);
}

TEST_CASE("ReportRequest 归一化为内部事件，仅保留上报所需字段")
{
    Harness h;
    const auto out = h.raw(AsstMsg::ReportRequest,
        { { "subtask", "ReportToYituliu" }, { "url", "https://backend.yituliu.cn/maa/upload/recruit" },
            { "body", R"({"uuid":"user"})" }, { "headers", { { "User-Agent", "MAA" } } },
            { "uuid", "device" }, { "ts", 1 } });
    REQUIRE(out.kind == bus::NormalizeKind::Internal);
    CHECK(out.event.type == "report.request");
    CHECK(out.event.payload == nlohmann::json { { "ts", 1000 }, { "subtask", "ReportToYituliu" }, { "url", "https://backend.yituliu.cn/maa/upload/recruit" }, { "body", R"({"uuid":"user"})" }, { "headers", { { "User-Agent", "MAA" } } } });
    CHECK(h.raw_string(AsstMsg::ReportRequest, "{not-json").kind == bus::NormalizeKind::Invalid);
    CHECK(h.raw_string(AsstMsg::ReportRequest, "[]").kind == bus::NormalizeKind::Invalid);
}

TEST_CASE("CoreStub 六链回放经归一化：task_chain/subtask 精选 kind/completed 汇总")
{
    tasks::TaskRunTracker tracker;
    std::int64_t clock_ms = 1000;
    std::mutex mutex;
    std::condition_variable cv;
    std::vector<bus::Event> events;
    bus::EventBus event_bus {
        [&](const std::string& type, const nlohmann::json& payload) {
            std::lock_guard lock(mutex);
            events.push_back({ type, payload });
            cv.notify_all();
        },
        nullptr,
        bus::EventNormalizer { std::bind_front(&tasks::TaskRunTracker::observe, &tracker),
            [&] { return clock_ms += 10; } }
    };
    event_bus.start();

    const core::CoreCallbacks callbacks {
        [&](core::AsstMsgId msg, std::string_view details) {
            event_bus.publish_raw(msg, details);
        },
    };

    core::CoreStub stub(callbacks, maaweb::test::fast_stub());
    REQUIRE(stub.load(core::CorePaths { }).ok);
    REQUIRE(stub.async_connect({ "adb", "127.0.0.1:5555", "General" }) > 0);
    {
        std::unique_lock lock(mutex);
        REQUIRE(cv.wait_for(lock, std::chrono::seconds(5), [&] {
            return std::any_of(events.begin(), events.end(),
                [](const bus::Event& e) { return e.type == "async_call"; });
        }));
    }

    const char* chains[] = { "StartUp", "Fight", "Award", "Mall", "Infrast", "Recruit" };
    for (const char* chain : chains) {
        REQUIRE(stub.append_task(chain, nlohmann::json::object()) > 0);
    }
    REQUIRE(stub.start());
    {
        std::unique_lock lock(mutex);
        REQUIRE(cv.wait_for(lock, std::chrono::seconds(10), [&] {
            return std::any_of(events.begin(), events.end(),
                [](const bus::Event& e) { return e.type == "completed"; });
        }));
    }

    event_bus.request_stop_and_drain();
    bool saw_mission = false;
    bool saw_drops = false;
    bool saw_facility = false;
    bool saw_recruit_result = false;
    bool saw_mall = false;
    bool saw_clue = false;
    std::vector<std::string> chain_starts;
    for (const bus::Event& e : events) {
        if (e.type == "task_chain" && e.payload.at("action") == "start") {
            chain_starts.push_back(e.payload.at("task_chain").get<std::string>());
        }
        if (e.type == "task_chain" && e.payload.at("action") == "error") {
            CHECK(false); // Stub 正常路径不应产 TaskChainError
        }
        if (e.type == "subtask") {
            const std::string kind = e.payload.at("kind").get<std::string>();
            saw_mission |= kind == "mission_started";
            saw_drops |= kind == "stage_drops";
            saw_facility |= kind == "enter_facility";
            saw_recruit_result |= kind == "recruit_result";
            saw_mall |= kind == "credit_full_only_buy_discount";
            saw_clue |= kind == "clue_exchange_unlocked";
        }
    }
    CHECK(chain_starts.size() == 6);
    CHECK(chain_starts.front() == "StartUp");
    CHECK(chain_starts.back() == "Recruit");
    CHECK(saw_mission);
    CHECK(saw_drops);
    CHECK(saw_facility);
    CHECK(saw_recruit_result);
    CHECK(saw_mall);
    CHECK(saw_clue);

    const auto completed = std::find_if(events.begin(), events.end(),
        [](const bus::Event& e) { return e.type == "completed"; });
    REQUIRE(completed != events.end());
    CHECK(completed->payload.at("finished_tasks").size() == 6);
    REQUIRE(completed->payload.at("chains").size() == 6);
    CHECK(completed->payload.at("chains")[0].at("task_chain") == "StartUp");
    CHECK(completed->payload.at("chains")[5].at("task_chain") == "Recruit");
    CHECK(completed->payload.at("duration_ms").get<std::int64_t>() > 0);
    CHECK_FALSE(tracker.current_chain().has_value());
}

TEST_CASE("Copilot 动作保留步骤详情，读取失败与地图不支持可区分")
{
    Harness h;
    const nlohmann::json action = { { "action", "Deploy" }, { "target", "芬" }, { "doc", "说明" },
        { "doc_color", "red" }, { "elapsed_time", 15 } };
    const auto out = h.raw(AsstMsg::SubTaskExtraInfo,
        subtask_details("Copilot", 12, "BattleProcessTask", "CopilotAction", action));
    CHECK(out.event.type == "subtask");
    CHECK(out.event.payload.at("task_id") == 12);
    CHECK(out.event.payload.at("kind") == "copilot_action");
    CHECK(out.event.payload.at("params") == action);
    const auto error = [&](const char* what) {
        return h.raw(AsstMsg::SubTaskError,
            subtask_details("Copilot", 0, "CopilotTask", what, { { "stage_name", "x" } })).event.payload;
    };
    CHECK(error("CopilotFileReadError").at("kind") == "copilot_file_read_error");
    const auto stage = error("CopilotStageNotSupported");
    CHECK(stage.at("kind") == "copilot_stage_not_supported");
    CHECK(stage.at("level") == "error");
    CHECK(stage.at("params").at("stage_name") == "x");
}

TEST_CASE("OperBoxInfo：仅内部传递拥有列表，不广播全量干员或写入事件日志")
{
    Harness h;
    const auto details = nlohmann::json::parse(R"({
        "done":true,"own_opers":[{"id":"char_002_amiya"}],"all_opers":[{"name":"阿米娅"}]
    })");
    const auto out = h.raw(AsstMsg::SubTaskExtraInfo,
        subtask_details("OperBox", 9, "OperBoxRecognitionTask", "OperBoxInfo", details));
    REQUIRE(out.kind == bus::NormalizeKind::Internal);
    CHECK(out.event.type == "operbox.info");
    CHECK(out.event.payload.at("own_opers") == details.at("own_opers"));
    auto progress = details;
    progress["done"] = false;
    const auto partial = h.raw(AsstMsg::SubTaskExtraInfo,
        subtask_details("OperBox", 9, "OperBoxRecognitionTask", "OperBoxInfo", progress));
    REQUIRE(partial.kind == bus::NormalizeKind::Internal);
    CHECK(partial.event.type == "operbox.info");
    CHECK(partial.event.payload.at("count") == 1);
    CHECK_FALSE(partial.event.payload.contains("own_opers"));
    CHECK_FALSE(out.event.payload.contains("all_opers"));
    CHECK(out.internal_log == nlohmann::json { { "ts", 1000 }, { "task_id", 9 }, { "count", 1 } });
}

TEST_CASE("执行记录：Mall 和 Award 精确匹配指定链的 ProcessTask 完成节点，保留原始详情")
{
    struct Node {
        const char* chain;
        const char* task;
        const char* kind;
        const char* level;
    };
    const Node nodes[] = {
        { "Mall", "StageDrops-Stars-3", "credit_fight_completed", "success" },
        { "Mall", "StageDrops-Stars-Adverse", "credit_fight_completed", "success" },
        { "Mall", "VisitLimited", "visit_completed", "info" },
        { "Mall", "VisitNextBlack", "visit_completed", "info" },
        { "Award", "MonthlyGreenTicketCompleted", "award_monthly_green_completed", "success" },
        { "Award", "MonthlyYellowTicketCompleted", "award_monthly_yellow_completed", "success" },
        { "Award", "MonthlyRedTicketCompleted", "award_monthly_red_completed", "success" },
        { "Award", "MonthlyGreenTicketUnderfunded", "award_monthly_green_underfunded", "warning" },
        { "Award", "MonthlyYellowTicketUnderfunded", "award_monthly_yellow_underfunded", "warning" },
        { "Award", "MonthlyRedTicketUnderfunded", "award_monthly_red_underfunded", "warning" },
        { "Award", "MonthlyYellowTicketBalanceUnrecognized", "award_monthly_yellow_balance_unrecognized", "warning" },
    };
    Harness h;
    for (const auto& [chain, task, kind, level] : nodes) {
        CAPTURE(task);
        auto details = process_details(chain, 7, task);
        const auto out = h.raw(AsstMsg::SubTaskCompleted, details);
        REQUIRE(out.kind == bus::NormalizeKind::Event);
        CHECK(out.event.type == "subtask");
        CHECK(out.event.payload == nlohmann::json {
                  { "ts", h.now },
                  { "task_chain", chain },
                  { "task_id", 7 },
                  { "kind", kind },
                  { "level", level },
                  { "params", details.at("details") },
                  { "source", { { "msg", "SubTaskCompleted" }, { "subtask", "ProcessTask" } } },
              });
        CHECK(h.raw(AsstMsg::SubTaskStart, details).kind == bus::NormalizeKind::Filtered);
        details["taskchain"] = "Fight";
        CHECK(h.raw(AsstMsg::SubTaskCompleted, details).kind == bus::NormalizeKind::Filtered);
        details["taskchain"] = chain;
        details["subtask"] = "Other";
        CHECK(h.raw(AsstMsg::SubTaskCompleted, details).kind == bus::NormalizeKind::Filtered);
        details["subtask"] = "ProcessTask";
        details["details"]["task"] = std::string(task) + "Next";
        CHECK(h.raw(AsstMsg::SubTaskCompleted, details).kind == bus::NormalizeKind::Filtered);
    }
}
