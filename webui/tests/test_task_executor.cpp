// POST /api/start 编排契约测试：
// tasks::start_task_queue 的前置拒绝、跳过 disabled、保序 append、
// append/start 失败回滚（clear_tasks），以及 Stub 端到端跑完队列。
#include "core/core_stub.h"
#include "tasks/task_executor.h"
#include "tasks/task_run_tracker.h"
#include "test_util.h"

#include <doctest/doctest.h>
#include <nlohmann/json.hpp>

#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

namespace core = maaweb::webui::core;
namespace tasks = maaweb::webui::tasks;

using core::AsstMsg;
using maaweb::test::Collector;
using maaweb::test::connect_stub;
using maaweb::test::eventually_true;
using maaweb::test::fast_stub;

// 记录队列操作，支持在清空、追加和启动时注入失败。
class RecordingStub : public core::CoreStub {
public:
    using CoreStub::CoreStub;

    struct Appended {
        std::string type;
        nlohmann::json params;
    };

    std::vector<Appended> appended;
    bool clear_requested = false;
    bool fail_clear = false;
    int fail_append_at = 0; // >0：第 N 次 append 返回 0
    bool fail_start = false;

    core::TaskId append_task(std::string_view type, const nlohmann::json& params) override
    {
        appended.push_back(Appended { std::string(type), params });
        if (fail_append_at > 0 && static_cast<int>(appended.size()) >= fail_append_at) {
            return core::kInvalidTaskId;
        }
        return CoreStub::append_task(type, params);
    }

    bool start() override
    {
        if (fail_start) {
            return false;
        }
        return CoreStub::start();
    }

    bool clear_tasks() override
    {
        clear_requested = true;
        return !fail_clear && CoreStub::clear_tasks();
    }
};

void load_and_connect(RecordingStub& stub, Collector& collector)
{
    REQUIRE(stub.load(core::CorePaths { }).ok);
    connect_stub(stub, collector);
}

nlohmann::json enabled_entry(const char* type, nlohmann::json params = nlohmann::json::object())
{
    return nlohmann::json {
        { "type", type },
        { "enabled", true },
        { "params", std::move(params) },
    };
}

} // namespace

TEST_CASE("start_task_queue 前置：未连接 / 运行中 / 空队列与全 disabled 拒绝")
{
    Collector collector;
    RecordingStub stub(collector.callbacks(), fast_stub());
    tasks::TaskRunTracker tracker;
    const auto start = [&](const nlohmann::json& queue) {
        return tasks::start_task_queue(stub, queue, tracker, { }, "Official");
    };

    const nlohmann::json queue = nlohmann::json::array({ enabled_entry("StartUp") });
    CHECK(start(queue).error == tasks::StartQueueError::NotConnected);
    CHECK_FALSE(stub.clear_requested);
    CHECK(stub.appended.empty());

    load_and_connect(stub, collector);

    CHECK(start(nlohmann::json::array()).error == tasks::StartQueueError::NoEnabledTasks);
    const nlohmann::json disabled = nlohmann::json::array({
        { { "type", "StartUp" }, { "enabled", false }, { "params", nlohmann::json::object() } },
    });
    CHECK(start(disabled).error == tasks::StartQueueError::NoEnabledTasks);
    CHECK_FALSE(stub.clear_requested); // 无启用任务不触碰 core 队列
    CHECK(stub.appended.empty());

    // 运行中重复 Start：先由 helper 自己 append/start 一轮，立即再调
    REQUIRE(stub.append_task("StartUp", nlohmann::json::object()) > 0);
    REQUIRE(stub.start());
    CHECK(stub.running());
    CHECK(start(queue).error == tasks::StartQueueError::TaskRunning);
    CHECK_FALSE(stub.clear_requested); // 拒绝发生在最前，不清理运行中队列

    REQUIRE(stub.stop());
    REQUIRE(collector.wait_for_msg(AsstMsg::TaskChainStopped));
    CHECK(eventually_true([&] { return !stub.running(); }));
    CHECK(stub.connected());

    // Stop 后可再次跑完整轮（无 Tracker/core 队列残留；独立 Start 仅 StartUp）
    REQUIRE(start(queue).ok());
    REQUIRE(collector.wait_for_msg(AsstMsg::AllTasksCompleted));
    CHECK(eventually_true([&] { return !stub.running(); }));
}

TEST_CASE("start_task_queue 正常：跳过 disabled、保序 append、Stub 跑完自然完成")
{
    Collector collector;
    RecordingStub stub(collector.callbacks(), fast_stub());
    load_and_connect(stub, collector);
    // 模拟上轮残留；下方用实际执行的任务链验证它未混入本轮。
    REQUIRE(stub.CoreStub::append_task("Fight", nlohmann::json::object()) > 0);

    const nlohmann::json queue = nlohmann::json::array({
        enabled_entry("StartUp", { { "client_type", "Official" }, { "account_name", "x" } }),
        { { "type", "Fight" }, { "enabled", false }, { "params", { { "stage", "1-7" } } } },
        enabled_entry("Award"),
    });

    tasks::TaskRunTracker tracker;
    REQUIRE(tasks::start_task_queue(stub, queue, tracker, { }, "Official").ok());
    const auto active = tracker.active_tasks();
    REQUIRE(active.size() == 2);
    CHECK(active[0].index == 0);
    CHECK(active[0].type == "StartUp");
    CHECK(active[0].task_id > 0);
    CHECK(active[1].index == 2); // 原队列下标（跳过 disabled Fight）
    CHECK(active[1].type == "Award");
    CHECK(active[1].task_id > active[0].task_id);
    CHECK_FALSE(tracker.active_task_id(1).has_value()); // disabled 不追加
    CHECK(stub.running()); // start() 返回即真

    REQUIRE(stub.appended.size() == 2);
    CHECK(stub.appended[0].type == "StartUp");
    CHECK(stub.appended[0].params.at("client_type") == "Official");
    CHECK(stub.appended[0].params.at("account_name") == "x");
    CHECK(stub.appended[1].type == "Award");

    REQUIRE(collector.wait_for_msg(AsstMsg::AllTasksCompleted));
    CHECK(eventually_true([&] { return !stub.running(); }));

    std::size_t started = 0;
    for (const auto& entry : collector.entries()) {
        if (entry.msg == static_cast<core::AsstMsgId>(AsstMsg::TaskChainStart)) {
            REQUIRE(started < active.size());
            CHECK(entry.details.at("taskchain") == active[started].type);
            CHECK(entry.details.at("taskid") == active[started].task_id);
            ++started;
        }
    }
    CHECK(started == active.size());
    CHECK(stub.connected());
}

TEST_CASE("start_task_queue 按全局客户端注入派生字段：旧残留值不生效")
{
    Collector collector;
    RecordingStub stub(collector.callbacks(), fast_stub());
    load_and_connect(stub, collector);

    nlohmann::json queue = nlohmann::json::array({
        enabled_entry("StartUp", { { "client_type", "Official" } }),
        enabled_entry("Fight", { { "stage", "1-7" }, { "client_type", "Official" }, { "server", "CN" } }),
        enabled_entry("Recruit", { { "select", nlohmann::json::array({ 4 }) },
                                    { "confirm", nlohmann::json::array({ 4 }) },
                                    { "server", "CN" } }),
        enabled_entry("CloseDown", { { "client_type", "Official" } }),
    });
    queue[2]["gui"]["recruit"]["disabled_first_tags"] = { "DPS" };

    tasks::TaskRunTracker tracker;
    REQUIRE(tasks::start_task_queue(stub, queue, tracker, { }, "YoStarEN").ok());
    REQUIRE(stub.appended.size() == 4);
    CHECK(stub.appended[0].params.at("client_type") == "YoStarEN");
    CHECK(stub.appended[1].params.at("client_type") == "YoStarEN");
    CHECK(stub.appended[1].params.at("server") == "US");
    CHECK(stub.appended[2].params.at("server") == "US");
    CHECK_FALSE(stub.appended[2].params.contains("gui"));
    CHECK_FALSE(stub.appended[2].params.contains("first_tags"));
    CHECK(stub.appended[3].params.at("client_type") == "YoStarEN");

    REQUIRE(collector.wait_for_msg(AsstMsg::AllTasksCompleted));
    CHECK(eventually_true([&] { return !stub.running(); }));
}

TEST_CASE("start_task_queue StartUp：按连接模式与客户端门控账号和启动客户端")
{
    Collector collector;
    RecordingStub stub(collector.callbacks(), fast_stub());
    load_and_connect(stub, collector);

    nlohmann::json entry = enabled_entry("StartUp",
        { { "account_name", " acc " }, { "start_game_enabled", true } });
    entry["gui"]["startup"]["account_switch_enabled"] = true;
    const nlohmann::json queue = nlohmann::json::array({ entry });
    tasks::TaskRunTracker tracker;

    REQUIRE(tasks::start_task_queue(
        stub, queue, tracker, { }, tasks::TaskContext { "Official", true })
            .ok());
    REQUIRE(stub.appended.size() == 1);
    CHECK(stub.appended[0].params.at("client_type") == "Official");
    CHECK(stub.appended[0].params.at("start_game_enabled") == false);
    CHECK_FALSE(stub.appended[0].params.contains("account_name"));
    REQUIRE(collector.wait_for_msg(AsstMsg::AllTasksCompleted));
    CHECK(eventually_true([&] { return !stub.running(); }));

    stub.appended.clear();
    REQUIRE(tasks::start_task_queue(
        stub, queue, tracker, { }, tasks::TaskContext { "YoStarEN", false })
            .ok());
    REQUIRE(stub.appended.size() == 1);
    CHECK(stub.appended[0].params.at("client_type") == "YoStarEN");
    CHECK(stub.appended[0].params.at("start_game_enabled") == true);
    CHECK_FALSE(stub.appended[0].params.contains("account_name"));
    REQUIRE(collector.wait_for_msg(AsstMsg::AllTasksCompleted));
    CHECK(eventually_true([&] { return !stub.running(); }));

    stub.appended.clear();
    entry["gui"]["startup"]["account_switch_enabled"] = false;
    const nlohmann::json switch_off = nlohmann::json::array({ entry });
    REQUIRE(tasks::start_task_queue(
        stub, switch_off, tracker, { }, tasks::TaskContext { "Official", false })
            .ok());
    REQUIRE(stub.appended.size() == 1);
    CHECK_FALSE(stub.appended[0].params.contains("account_name"));
    CHECK(stub.appended[0].params.at("start_game_enabled") == true);
    REQUIRE(collector.wait_for_msg(AsstMsg::AllTasksCompleted));
    CHECK(eventually_true([&] { return !stub.running(); }));
}

TEST_CASE("start_task_queue Recruit：一次性加急按选区注入并登记，不污染队列与下一轮")
{
    Collector collector;
    RecordingStub stub(collector.callbacks(), fast_stub());
    load_and_connect(stub, collector);

    nlohmann::json queue = nlohmann::json::array({
        enabled_entry("Recruit", { { "select", nlohmann::json::array({ 4 }) }, { "confirm", nlohmann::json::array({ 3, 4 }) } }),
        enabled_entry("Recruit", { { "select", nlohmann::json::array({ 4 }) }, { "confirm", nlohmann::json::array({ 4 }) } }),
    });
    const auto queue_before = queue;
    tasks::TaskRunTracker tracker;
    tasks::StartSelection selection;
    selection.recruit_expedite_once.insert(1);
    REQUIRE(tasks::start_task_queue(stub, queue, tracker, selection, "Official").ok());
    REQUIRE(stub.appended.size() == 2);
    CHECK_FALSE(stub.appended[0].params.contains("expedite"));
    CHECK(stub.appended[1].params.at("expedite") == true);
    CHECK(stub.appended[1].params.at("server") == "CN");
    CHECK(queue == queue_before); // 选区注入不写回队列
    const auto active = tracker.active_tasks();
    REQUIRE(active.size() == 2);
    CHECK_FALSE(active[0].expedite_once);
    CHECK(active[1].expedite_once);
    CHECK_FALSE(tracker.expedite_once(active[0].task_id));
    CHECK(tracker.expedite_once(active[1].task_id));

    REQUIRE(collector.wait_for_msg(AsstMsg::AllTasksCompleted));
    CHECK(eventually_true([&] { return !stub.running(); }));

    stub.appended.clear();
    tasks::StartSelection next;
    REQUIRE(tasks::start_task_queue(stub, queue, tracker, next, "Official").ok());
    REQUIRE(stub.appended.size() == 2);
    CHECK_FALSE(stub.appended[0].params.contains("expedite"));
    CHECK_FALSE(stub.appended[1].params.contains("expedite"));
    const auto next_active = tracker.active_tasks();
    REQUIRE(next_active.size() == 2);
    CHECK_FALSE(next_active[1].expedite_once);
    CHECK_FALSE(tracker.expedite_once(next_active[1].task_id));
    CHECK(eventually_true([&] { return !stub.running(); }));
}

TEST_CASE("start_task_queue 启动前清空失败：拒绝追加任务")
{
    Collector collector;
    RecordingStub stub(collector.callbacks(), fast_stub());
    load_and_connect(stub, collector);
    stub.fail_clear = true;

    tasks::TaskRunTracker tracker;
    const auto queue = nlohmann::json::array({ enabled_entry("StartUp") });
    const auto result = tasks::start_task_queue(stub, queue, tracker, { }, "Official");
    CHECK(result.error == tasks::StartQueueError::StartFailed);
    CHECK(stub.appended.empty());
    CHECK(tracker.active_tasks().empty());
    CHECK_FALSE(stub.running());
}

TEST_CASE("start_task_queue append 失败：回滚已追加任务并定位原队列下标")
{
    Collector collector;
    RecordingStub stub(collector.callbacks(), fast_stub());
    load_and_connect(stub, collector);
    stub.fail_append_at = 2;

    const nlohmann::json queue = nlohmann::json::array({
        enabled_entry("StartUp"),
        { { "type", "Fight" }, { "enabled", false }, { "params", nlohmann::json::object() } },
        enabled_entry("Award"),
    });

    tasks::TaskRunTracker tracker;
    const auto result = tasks::start_task_queue(stub, queue, tracker, { }, "Official");
    CHECK(result.error == tasks::StartQueueError::AppendFailed);
    CHECK(tracker.active_tasks().empty());
    CHECK(result.index == 2); // 原始队列下标（含 disabled 项）
    CHECK(result.type == "Award");
    CHECK_FALSE(stub.running());

    // 回滚后待跑队列为空：正常 start 必须拒绝（不能让半套队列残留）
    stub.fail_append_at = 0;
    CHECK_FALSE(stub.start());
    CHECK(stub.connected());
}

TEST_CASE("start_task_queue start 失败：回滚全部已追加任务")
{
    Collector collector;
    RecordingStub stub(collector.callbacks(), fast_stub());
    load_and_connect(stub, collector);
    stub.fail_start = true;

    const nlohmann::json queue = nlohmann::json::array({
        enabled_entry("StartUp"),
        enabled_entry("Award"),
    });

    tasks::TaskRunTracker tracker;
    const auto result = tasks::start_task_queue(stub, queue, tracker, { }, "Official");
    CHECK(result.error == tasks::StartQueueError::StartFailed);
    CHECK(tracker.active_tasks().empty());
    CHECK_FALSE(stub.running());

    stub.fail_start = false;
    CHECK_FALSE(stub.start()); // core 侧无残留任务
    CHECK(stub.connected());
}

TEST_CASE("start_task_queue Once：仅运行指定条目（忽略 enabled），原下标登记 active_tasks")
{
    Collector collector;
    RecordingStub stub(collector.callbacks(), fast_stub());
    load_and_connect(stub, collector);

    const nlohmann::json queue = nlohmann::json::array({
        enabled_entry("StartUp"),
        { { "type", "Fight" }, { "enabled", false }, { "params", { { "stage", "1-7" } } } },
        enabled_entry("Award"),
    });

    tasks::TaskRunTracker tracker;
    const tasks::StartSelection selection { tasks::StartSelectionKind::Once, 1 };
    REQUIRE(tasks::start_task_queue(stub, queue, tracker, selection, "Official").ok());
    REQUIRE(stub.appended.size() == 1);
    CHECK(stub.appended[0].type == "Fight");
    CHECK(stub.appended[0].params.at("stage") == "1-7");
    const auto active = tracker.active_tasks();
    REQUIRE(active.size() == 1);
    CHECK(active[0].index == 1);
    CHECK(active[0].type == "Fight");
    CHECK(active[0].task_id > 0);

    REQUIRE(collector.wait_for_msg(AsstMsg::AllTasksCompleted));
    CHECK(eventually_true([&] { return !stub.running(); }));
}

TEST_CASE("start_task_queue FromHere：跳过前面条目与禁用项，保序执行后续")
{
    Collector collector;
    RecordingStub stub(collector.callbacks(), fast_stub());
    load_and_connect(stub, collector);

    const nlohmann::json queue = nlohmann::json::array({
        enabled_entry("StartUp"),
        enabled_entry("Fight"),
        { { "type", "Infrast" }, { "enabled", false }, { "params", nlohmann::json::object() } },
        enabled_entry("Award"),
    });

    tasks::TaskRunTracker tracker;
    const tasks::StartSelection selection { tasks::StartSelectionKind::FromHere, 1 };
    REQUIRE(tasks::start_task_queue(stub, queue, tracker, selection, "Official").ok());
    const auto active = tracker.active_tasks();
    REQUIRE(active.size() == 2);
    CHECK(active[0].index == 1);
    CHECK(active[0].type == "Fight");
    CHECK(active[1].index == 3);
    CHECK(active[1].type == "Award");
    CHECK_FALSE(tracker.active_task_id(0).has_value());
    CHECK_FALSE(tracker.active_task_id(2).has_value());

    REQUIRE(collector.wait_for_msg(AsstMsg::AllTasksCompleted));
    CHECK(eventually_true([&] { return !stub.running(); }));
}

TEST_CASE("validate_start_selection：不依赖连接状态即可拒绝空队列与越界")
{
    const nlohmann::json queue = nlohmann::json::array({
        enabled_entry("StartUp"),
        { { "type", "Fight" }, { "enabled", false }, { "params", nlohmann::json::object() } },
    });
    CHECK(tasks::validate_start_selection(nlohmann::json::array(), {}).error
        == tasks::StartQueueError::NoEnabledTasks);
    const auto disabled_only = nlohmann::json::array({
        { { "type", "StartUp" }, { "enabled", false }, { "params", nlohmann::json::object() } },
    });
    CHECK(tasks::validate_start_selection(disabled_only, {}).error
        == tasks::StartQueueError::NoEnabledTasks);
    const auto out_of_range = tasks::validate_start_selection(
        queue, tasks::StartSelection { tasks::StartSelectionKind::Once, 5 });
    CHECK(out_of_range.error == tasks::StartQueueError::IndexOutOfRange);
    CHECK(out_of_range.index == 5);
    CHECK(tasks::validate_start_selection(queue, {}).error == tasks::StartQueueError::None);
    const auto from_here_none = tasks::validate_start_selection(
        queue, tasks::StartSelection { tasks::StartSelectionKind::FromHere, 1 });
    CHECK(from_here_none.error == tasks::StartQueueError::NoEnabledTasks);
}

TEST_CASE("start_task_queue 未登记任务类型：选区内拒绝，未选中/禁用不阻塞")
{
    Collector collector;
    RecordingStub stub(collector.callbacks(), fast_stub());
    load_and_connect(stub, collector);

    nlohmann::json queue = nlohmann::json::array({
        enabled_entry("StartUp"),
        enabled_entry("UserDataUpdate", { { "UpdateOperBox", true } }),
        { { "type", "DepotMaintain" }, { "enabled", false },
            { "params", nlohmann::json::object() } },
        enabled_entry("Award"),
    });

    tasks::TaskRunTracker tracker;
    const auto all = tasks::start_task_queue(stub, queue, tracker, { }, "Official");
    CHECK(all.error == tasks::StartQueueError::UnknownTaskType);
    CHECK(all.index == 1);
    CHECK(all.type == "UserDataUpdate");
    CHECK(std::string(tasks::start_queue_error_code(all.error)) == "unknown_task_type");
    CHECK(all.error_params()
        == nlohmann::json { { "index", 1 }, { "type", "UserDataUpdate" } });
    CHECK_FALSE(stub.clear_requested); // 拒绝发生在清空/追加之前
    CHECK(stub.appended.empty());
    CHECK(tracker.active_tasks().empty());

    // 单次运行未知条目同样拒绝。
    const auto once = tasks::start_task_queue(
        stub, queue, tracker, { tasks::StartSelectionKind::Once, 1 }, "Official");
    CHECK(once.error == tasks::StartQueueError::UnknownTaskType);
    CHECK(stub.appended.empty());

    // 选区只校验不依赖连接状态。
    CHECK(tasks::validate_start_selection(queue, { }).error
        == tasks::StartQueueError::UnknownTaskType);

    // 未知条目禁用后不参与选区：其余任务照常执行。
    queue[1]["enabled"] = false;
    CHECK(tasks::validate_start_selection(queue, { }).error == tasks::StartQueueError::None);
    REQUIRE(tasks::start_task_queue(stub, queue, tracker, { }, "Official").ok());
    REQUIRE(stub.appended.size() == 2);
    CHECK(stub.appended[0].type == "StartUp");
    CHECK(stub.appended[1].type == "Award");
    REQUIRE(collector.wait_for_msg(AsstMsg::AllTasksCompleted));
    CHECK(eventually_true([&] { return !stub.running(); }));
}

TEST_CASE("start_task_queue Once/FromHere 边界：越界与无启用项拒绝且不触碰 core")
{
    Collector collector;
    RecordingStub stub(collector.callbacks(), fast_stub());
    load_and_connect(stub, collector);

    const nlohmann::json queue = nlohmann::json::array({
        enabled_entry("StartUp"),
        { { "type", "Fight" }, { "enabled", false }, { "params", nlohmann::json::object() } },
    });

    tasks::TaskRunTracker tracker;
    const auto out_of_range = tasks::start_task_queue(
        stub, queue, tracker, { tasks::StartSelectionKind::Once, 5 }, "Official");
    CHECK(out_of_range.error == tasks::StartQueueError::IndexOutOfRange);
    CHECK(out_of_range.index == 5);
    CHECK_FALSE(stub.clear_requested);
    CHECK(stub.appended.empty());

    const auto none_from_here = tasks::start_task_queue(
        stub, queue, tracker, { tasks::StartSelectionKind::FromHere, 1 }, "Official");
    CHECK(none_from_here.error == tasks::StartQueueError::NoEnabledTasks);
    CHECK_FALSE(stub.clear_requested);
    CHECK(stub.appended.empty());
    CHECK(stub.connected());
}
