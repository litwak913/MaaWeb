// M2 MaaCoreAdapter 契约测试（002 条目④）：以 Stub 驱动全接口
// （连接 → append → start → 事件序列 → stop），回放序列断言对齐真 core 的
// details_json 事实结构（Assistant.cpp / AdbController.cpp / AbstractTask.cpp）。
// Native 装载失败路径默认运行，真实 core 契约由 MAAWEB_TEST_CORE_DIR 启用；
// 全流程（真连接 + 任务执行）防漂移走手动冒烟（002 风险表）。
// 时序：StubConfig 注入 1ms 步进，等待一律走 condvar + 超时（5s 上界，远大于节奏）。
#include "core/core_native.h"
#include "core/core_paths.h"
#include "core/core_stub.h"
#include "core/maa_core_adapter.h"
#include "test_util.h"

#include <doctest/doctest.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <fstream>
#include <functional>
#include <future>
#include <mutex>
#include <optional>
#include <semaphore>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace {

namespace core = maaweb::webui::core;

using core::AsstMsg;
using core::AsstMsgId;
using maaweb::test::TempDir;

// 回调采集器：模拟 bus 生产者侧的线程边界（回调发生在 Stub 回放线程，
// 消费/断言在测试线程——规则 3 的并发形态在测试中同样成立）
class Collector {
public:
    struct Entry {
        AsstMsgId msg;
        nlohmann::json details;
    };

    core::CoreCallbacks callbacks()
    {
        return core::CoreCallbacks { [this](AsstMsgId msg, std::string_view details) {
            std::lock_guard lock(mutex_);
            entries_.push_back(Entry { msg, nlohmann::json::parse(details) });
            cv_.notify_all();
        } };
    }

    // 等待累计事件数达到 count（超时 false）
    bool wait_for(std::size_t count,
        std::chrono::milliseconds timeout = std::chrono::milliseconds(5000))
    {
        std::unique_lock lock(mutex_);
        return cv_.wait_for(lock, timeout, [&] { return entries_.size() >= count; });
    }

    // 等待指定 msg 出现（超时 false）
    bool wait_for_msg(AsstMsg msg, std::chrono::milliseconds timeout = std::chrono::milliseconds(5000))
    {
        const auto target = static_cast<AsstMsgId>(msg);
        std::unique_lock lock(mutex_);
        return cv_.wait_for(lock, timeout, [&] {
            return std::any_of(entries_.begin(), entries_.end(),
                [&](const Entry& e) { return e.msg == target; });
        });
    }

    // 等待指定 async_call_id 的 AsyncCallInfo 出现并返回其 details（超时返回 nullopt）
    std::optional<nlohmann::json> wait_for_async_result(core::AsyncCallId call_id,
        std::chrono::milliseconds timeout = std::chrono::milliseconds(5000))
    {
        const auto target = static_cast<AsstMsgId>(AsstMsg::AsyncCallInfo);
        std::unique_lock lock(mutex_);
        const bool found = cv_.wait_for(lock, timeout, [&] {
            return std::any_of(entries_.begin(), entries_.end(), [&](const Entry& e) {
                return e.msg == target && e.details.value("async_call_id", 0) == call_id;
            });
        });
        if (!found) {
            return std::nullopt;
        }
        for (const Entry& e : entries_) {
            if (e.msg == target && e.details.value("async_call_id", 0) == call_id) {
                return std::optional<nlohmann::json>(std::in_place, e.details);
            }
        }
        return std::nullopt;
    }

    std::vector<Entry> entries() const
    {
        std::lock_guard lock(mutex_);
        return entries_;
    }

private:
    mutable std::mutex mutex_;
    std::condition_variable cv_;
    std::vector<Entry> entries_;
};

// 测试专用快速步进（daemon 装配用默认 150ms）
core::StubConfig fast_stub()
{
    return core::StubConfig { std::chrono::milliseconds(1) };
}

// 轮询等待状态位翻转（允许回放线程与断言线程的微小竞态）
bool eventually_true(const std::function<bool()>& probe)
{
    for (int i = 0; i < 500; ++i) { // 500 x 2ms = 1s 上界
        if (probe()) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return probe();
}

// 连接到就绪态的公共前奏
void connect_stub(core::MaaCoreAdapter& adapter, Collector& collector)
{
    REQUIRE(adapter.load(core::CorePaths { }).ok);
    REQUIRE(adapter.async_connect({ "adb", "127.0.0.1:5555", "General" }) > 0);
    REQUIRE(collector.wait_for(3)); // UuidGot + Connected + AsyncCallInfo
    REQUIRE(eventually_true([&] { return adapter.connected(); }));
}

// 两种实现都能在未连接时验证队列参数，无需启动任务。
void check_task_params_contract(core::MaaCoreAdapter& adapter)
{
    using nlohmann::json;
    const json startup = { { "client_type", "Official" } };
    const auto id = adapter.append_task("StartUp", startup);
    REQUIRE(id > 0);
    CHECK(adapter.set_task_params(id, startup));
    CHECK(adapter.append_task("NotATask", json::object()) == core::kInvalidTaskId);
    CHECK_FALSE(adapter.set_task_params(999999, json::object()));

    for (const auto& empty : { json(), json(json::value_t::discarded), json::object() }) {
        const auto fight = adapter.append_task("Fight", empty);
        REQUIRE(fight > 0);
        CHECK(adapter.set_task_params(fight, empty));
    }
    for (const auto& invalid : { json::array(), json("text"), json(1), json(false) }) {
        CAPTURE(invalid.type_name());
        CHECK(adapter.append_task("StartUp", invalid) == core::kInvalidTaskId);
        CHECK_FALSE(adapter.set_task_params(id, invalid));
    }
    CHECK(adapter.clear_tasks());
    CHECK_FALSE(adapter.set_task_params(id, startup));
}

} // namespace

// ---- 装载与版本 ----

TEST_CASE("load/version 契约：Stub 装载恒成功，版本为明确假体标识，初始无连接")
{
    core::CoreStub stub(core::CoreCallbacks { }, fast_stub());
    const core::CoreLoadResult result = stub.load(core::CorePaths { });
    CHECK(result.ok);
    CHECK(stub.version() == "stub");
    CHECK_FALSE(stub.connected());
    CHECK_FALSE(stub.running());
    CHECK_FALSE(stub.screencap().has_value());
}

TEST_CASE("CoreNative::load：动态库不存在时返回 lib_missing")
{
    const TempDir tmp;
    core::CoreNative native(core::CoreCallbacks { });
    const auto result = native.load({ tmp.path / core::kCoreLibName, tmp.path, tmp.path });
    CHECK_FALSE(result.ok);
    CHECK(result.code == "lib_missing");
}

TEST_CASE("CoreNative::load：文本文件冒充动态库时返回 dlopen_failed")
{
    const TempDir tmp;
    const auto lib = tmp.path / core::kCoreLibName;
    std::ofstream file(lib);
    file << "not a shared library";
    file.close();
    REQUIRE(file.good());

    core::CoreNative native(core::CoreCallbacks { });
    const auto result = native.load({ lib, tmp.path, tmp.path });
    CHECK_FALSE(result.ok);
    CHECK(result.code == "dlopen_failed");
}

// ---- 连接 ----

TEST_CASE("连接成功契约：UuidGot → Connected → AsyncCallInfo(ret=true, id 匹配)")
{
    Collector collector;
    core::CoreStub stub(collector.callbacks(), fast_stub());
    REQUIRE(stub.load(core::CorePaths { }).ok);

    const auto call_id = stub.async_connect({ "adb", "127.0.0.1:5555", "MuMuEmulator12" });
    CHECK(call_id > 0);

    REQUIRE(collector.wait_for(3));
    const auto entries = collector.entries();
    REQUIRE(entries.size() == 3); // 无后续事件（此连接不再产生回调）

    // UuidGot：顶层 uuid 空（未取得前），details 内补 uuid（AdbController.cpp:1338）
    CHECK(entries[0].msg == static_cast<AsstMsgId>(AsstMsg::ConnectionInfo));
    CHECK(entries[0].details["what"] == "UuidGot");
    CHECK(entries[0].details["uuid"] == "");
    CHECK(entries[0].details["details"]["uuid"] == "STUB-DEVICE");
    CHECK(entries[0].details["details"]["adb"] == "adb");

    // Connected：顶层 uuid 已置（AdbController.cpp:1454）
    CHECK(entries[1].msg == static_cast<AsstMsgId>(AsstMsg::ConnectionInfo));
    CHECK(entries[1].details["what"] == "Connected");
    CHECK(entries[1].details["uuid"] == "STUB-DEVICE");
    CHECK(entries[1].details["why"] == "");

    // AsyncCallInfo：async_call_id 关联 + details.ret 判定成功（Assistant.cpp:854）
    CHECK(entries[2].msg == static_cast<AsstMsgId>(AsstMsg::AsyncCallInfo));
    CHECK(entries[2].details["what"] == "Connect");
    CHECK(entries[2].details["async_call_id"] == call_id);
    CHECK(entries[2].details["details"]["ret"] == true);

    CHECK(stub.connected()); // AsyncCallInfo 投递前 connected_ 已就位，无需轮询等待
}

TEST_CASE("连接状态先于结果回调可见：AsyncCallInfo 回调内即查到对应 connected()")
{
    std::mutex mutex;
    std::condition_variable cv;
    std::vector<std::pair<core::AsyncCallId, bool>> observed;
    const core::CoreStub* stub_ptr = nullptr;

    core::CoreStub stub(
        core::CoreCallbacks { [&](core::AsstMsgId msg, std::string_view details) {
            const auto parsed = nlohmann::json::parse(details);
            if (msg != static_cast<AsstMsgId>(AsstMsg::AsyncCallInfo)
                || parsed.value("what", std::string { }) != "Connect") {
                return;
            }
            // emit 不持锁，可在回调线程安全重入查询；同步验证事件到达瞬间的状态
            const bool connected_now = stub_ptr->connected();
            std::lock_guard lock(mutex);
            observed.emplace_back(parsed.at("async_call_id").get<core::AsyncCallId>(),
                connected_now);
            cv.notify_all();
        } },
        fast_stub());
    stub_ptr = &stub;
    REQUIRE(stub.load(core::CorePaths { }).ok);

    const auto ok_id = stub.async_connect({ "adb", "127.0.0.1:5555", "General" });
    REQUIRE(ok_id > core::kInvalidAsyncCallId);
    {
        std::unique_lock lock(mutex);
        REQUIRE(cv.wait_for(lock, std::chrono::milliseconds(5000),
            [&] { return observed.size() >= 1; }));
        CHECK(observed[0] == std::make_pair(ok_id, true));
    }

    const auto fail_id
        = stub.async_connect({ "adb", std::string(core::kStubFailAddress), "General" });
    REQUIRE(fail_id > core::kInvalidAsyncCallId);
    {
        std::unique_lock lock(mutex);
        REQUIRE(cv.wait_for(lock, std::chrono::milliseconds(5000),
            [&] { return observed.size() >= 2; }));
        CHECK(observed[1] == std::make_pair(fail_id, false));
    }
}

TEST_CASE("连接失败契约：保留地址 __fail__ → ConnectFailed + AsyncCallInfo(ret=false)")
{
    Collector collector;
    core::CoreStub stub(collector.callbacks(), fast_stub());
    REQUIRE(stub.load(core::CorePaths { }).ok);

    const auto call_id = stub.async_connect(
        { "adb", std::string(core::kStubFailAddress), "General" });
    CHECK(call_id > 0); // 受理成功；失败经回调回传（异步语义）

    REQUIRE(collector.wait_for(2));
    const auto entries = collector.entries();
    REQUIRE(entries.size() == 2);
    CHECK(entries[0].msg == static_cast<AsstMsgId>(AsstMsg::ConnectionInfo));
    CHECK(entries[0].details["what"] == "ConnectFailed");
    CHECK(entries[0].details["why"].get<std::string>().empty() == false);
    CHECK(entries[1].msg == static_cast<AsstMsgId>(AsstMsg::AsyncCallInfo));
    CHECK(entries[1].details["async_call_id"] == call_id);
    CHECK(entries[1].details["details"]["ret"] == false);
    CHECK_FALSE(stub.connected());
}

TEST_CASE("连续提交 21 次 async_connect：FIFO 回放不丢任务，每个 call_id 各回一次结果")
{
    Collector collector;
    core::CoreStub stub(collector.callbacks(), fast_stub());
    REQUIRE(stub.load(core::CorePaths { }).ok);

    std::vector<core::AsyncCallId> call_ids;
    for (int i = 0; i < 21; ++i) {
        const auto id = stub.async_connect(
            { "adb", "127.0.0.1:" + std::to_string(5555 + i), "General" });
        REQUIRE(id > core::kInvalidAsyncCallId);
        call_ids.push_back(id);
    }

    const auto last = collector.wait_for_async_result(call_ids.back());
    REQUIRE(last.has_value());
    CHECK(last->at("details").at("ret") == true);
    CHECK(eventually_true([&] { return stub.connected(); }));

    std::vector<core::AsyncCallId> completed;
    for (const auto& entry : collector.entries()) {
        if (entry.msg == static_cast<AsstMsgId>(AsstMsg::AsyncCallInfo)
            && entry.details.at("what") == "Connect") {
            completed.push_back(entry.details.at("async_call_id").get<core::AsyncCallId>());
        }
    }
    CHECK(completed == call_ids); // 无丢失、无重复、按受理顺序完成
}

TEST_CASE("任务运行中提交 async_connect：异步回 ret=false，任务与连接态不受影响")
{
    Collector collector;
    core::CoreStub stub(collector.callbacks(), fast_stub());
    connect_stub(stub, collector);

    REQUIRE(stub.append_task("Fight", nlohmann::json::object()) > 0);
    REQUIRE(stub.start());
    REQUIRE(stub.running());

    const auto call_id = stub.async_connect({ "adb", "127.0.0.1:5555", "General" });
    REQUIRE(call_id > core::kInvalidAsyncCallId);
    const auto result = collector.wait_for_async_result(call_id);
    REQUIRE(result.has_value());
    CHECK(result->at("what") == "Connect");
    CHECK(result->at("details").at("ret") == false);
    CHECK(stub.connected());

    REQUIRE(collector.wait_for_msg(AsstMsg::AllTasksCompleted));
    CHECK(eventually_true([&] { return !stub.running(); }));
    CHECK(stub.connected());
}

TEST_CASE("未装载先连接：提交失败（id ≤ 0）且无任何事件")
{
    Collector collector;
    core::CoreStub stub(collector.callbacks(), fast_stub());
    CHECK(stub.async_connect({ "adb", "127.0.0.1:5555", "General" }) <= core::kInvalidAsyncCallId);
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    CHECK(collector.entries().empty());
}

// ---- 实例选项 ----

TEST_CASE("set_instance_option 值域：TouchMode 白名单、ClientType 任意、未知键拒绝")
{
    core::CoreStub stub(core::CoreCallbacks { }, fast_stub());
    // 装载前置（对齐 Native：AsstSetInstanceOption 需要实例 handle）
    CHECK_FALSE(stub.set_instance_option(core::InstanceOptionKey::TouchMode, "adb"));
    REQUIRE(stub.load(core::CorePaths { }).ok);
    CHECK(stub.set_instance_option(core::InstanceOptionKey::TouchMode, "adb"));
    CHECK(stub.set_instance_option(core::InstanceOptionKey::TouchMode, "minitouch"));
    CHECK(stub.set_instance_option(core::InstanceOptionKey::TouchMode, "MumuExtras"));
    CHECK(stub.set_instance_option(core::InstanceOptionKey::TouchMode, "MaaFw"));
    CHECK(stub.set_instance_option(core::InstanceOptionKey::TouchMode, "MacPlayTools"));
    CHECK(stub.set_instance_option(core::InstanceOptionKey::TouchMode, "MaaFwAdb")); // 弃用值 core 仍受理
    CHECK_FALSE(stub.set_instance_option(core::InstanceOptionKey::TouchMode, "OpenTouch")); // 不存在的老值
    CHECK(stub.set_instance_option(core::InstanceOptionKey::ClientType, "Official"));
    CHECK(stub.set_instance_option(core::InstanceOptionKey::ClientType, "YoStarJP"));
    CHECK_FALSE(stub.set_instance_option(static_cast<core::InstanceOptionKey>(99), "x"));
}

// ---- 连接附加配置（M2 Native 轮 D-c）----

TEST_CASE("set_connection_extras 契约：非空 name + 对象 extras 受理；空名/非对象拦截")
{
    core::CoreStub stub(core::CoreCallbacks { }, fast_stub());
    REQUIRE(stub.load(core::CorePaths { }).ok);
    // 校验对齐 Native（C API 返回 void 且 core 对非对象输入行为未定义，适配器层拦截）
    CHECK(stub.set_connection_extras(
        "MaaFw", nlohmann::json { { "control_unit", "MaaLinuxControlUnit" } }));
    CHECK(stub.set_connection_extras("MumuExtras", nlohmann::json::object()));
    CHECK_FALSE(stub.set_connection_extras("", nlohmann::json::object()));
    CHECK_FALSE(stub.set_connection_extras("MaaFw", nlohmann::json::array()));
    CHECK_FALSE(stub.set_connection_extras("MaaFw", nlohmann::json("str")));
    // 未装载同样拦截（对齐其他操作方法的装载前置）
    core::CoreStub unloaded(core::CoreCallbacks { }, fast_stub());
    CHECK_FALSE(unloaded.set_connection_extras("MaaFw", nlohmann::json::object()));
}

// ---- 任务队列 ----

TEST_CASE("Stub：append_task 与 set_task_params 共用对象参数契约")
{
    core::CoreStub stub(core::CoreCallbacks { }, fast_stub());
    CHECK(stub.append_task("Fight", nlohmann::json { }) == core::kInvalidTaskId); // 未 load
    REQUIRE(stub.load(core::CorePaths { }).ok);
    CHECK(stub.append_task("Debug", nlohmann::json::object()) == core::kInvalidTaskId);
    check_task_params_contract(stub);
}

TEST_CASE("Stub：排队改参影响回放，运行中受理但保持出队时的关卡，完成后拒绝")
{
    Collector collector;
    core::CoreStub stub(collector.callbacks(), core::StubConfig { std::chrono::milliseconds(50) });
    connect_stub(stub, collector);
    const auto id = stub.append_task("Fight", nlohmann::json { { "stage", "1-7" } });
    REQUIRE(id > 0);
    REQUIRE(stub.set_task_params(id, nlohmann::json { { "stage", "CE-6" } }));
    REQUIRE(stub.start());
    REQUIRE(collector.wait_for_msg(AsstMsg::TaskChainStart));
    CHECK_FALSE(stub.set_task_params(id, nlohmann::json::array()));
    CHECK(stub.set_task_params(id, nlohmann::json { { "stage", "LS-6" } }));
    REQUIRE(collector.wait_for_msg(AsstMsg::AllTasksCompleted));
    CHECK(eventually_true([&] { return !stub.running(); }));

    bool saw_stage = false;
    for (const auto& entry : collector.entries()) {
        if (entry.msg == static_cast<AsstMsgId>(AsstMsg::SubTaskExtraInfo)
            && entry.details.value("what", "") == "StageDrops") {
            saw_stage = true;
            CHECK(entry.details["details"]["stage"]["stageCode"] == "CE-6");
        }
    }
    CHECK(saw_stage);
    CHECK_FALSE(stub.set_task_params(id, nlohmann::json { { "stage", "1-7" } })); // 已完成
    CHECK_FALSE(stub.set_task_params(9999, nlohmann::json::object())); // 未知 id
    CHECK_FALSE(stub.set_task_params(0, nlohmann::json::object())); // 非法 id
}

TEST_CASE("set_task_params 运行中受理，停止后拒绝")
{
    Collector collector;
    core::CoreStub stub(collector.callbacks(),
        core::StubConfig { std::chrono::milliseconds(100) });
    connect_stub(stub, collector);
    const auto id = stub.append_task("Fight", nlohmann::json { });
    REQUIRE(id > 0);
    REQUIRE(stub.start());
    REQUIRE(collector.wait_for_msg(AsstMsg::TaskChainStart));
    CHECK(stub.set_task_params(id, nlohmann::json { { "times", 0 } })); // 运行中
    REQUIRE(stub.stop());
    REQUIRE(collector.wait_for_msg(AsstMsg::TaskChainStopped));
    CHECK(eventually_true([&] { return !stub.running(); }));
    CHECK_FALSE(stub.set_task_params(id, nlohmann::json { { "times", 1 } })); // 停止后拒绝
}

// ---- 启动前置条件 ----

TEST_CASE("start 前置条件：未连接 / 空队列拒绝；连接且非空受理，running 同步为真")
{
    Collector collector;
    core::CoreStub stub(collector.callbacks(), fast_stub());
    REQUIRE(stub.load(core::CorePaths { }).ok);
    CHECK(stub.append_task("Fight", nlohmann::json { }) > 0);
    CHECK_FALSE(stub.start()); // 未连接
    connect_stub(stub, collector);
    CHECK(stub.set_task_params(1, nlohmann::json { { "stage", "CE-6" } }));
    REQUIRE(stub.start());
    CHECK(stub.running()); // start() 返回即真（同步置位契约）
    REQUIRE(collector.wait_for_msg(AsstMsg::AllTasksCompleted));
    CHECK(eventually_true([&] { return !stub.running(); }));
    CHECK_FALSE(stub.start()); // 队列已空（自然跑完）
}

// ---- 全流程 ----

TEST_CASE("全流程契约：连接 → append → start → 逐链事件序列 → AllTasksCompleted")
{
    Collector collector;
    core::CoreStub stub(collector.callbacks(), fast_stub());
    connect_stub(stub, collector);

    const auto fight = stub.append_task("Fight", nlohmann::json { });
    const auto award = stub.append_task("Award", nlohmann::json { });
    REQUIRE(fight == 1);
    REQUIRE(award == 2);
    CHECK(stub.screencap(false).has_value()); // 连接后可截图（缓存帧，不产生事件）

    REQUIRE(stub.start());
    CHECK(stub.running());

    // 事件预算（Stub 六链精选脚本）：Fight = Start + 5 脚本事件 + Completed = 7；
    // Award = Start + 2 脚本事件 + Completed = 4；AllTasksCompleted = 1；合计 12 + 连接 3 = 15
    REQUIRE(collector.wait_for(3 + 12));

    const auto entries = collector.entries();
    REQUIRE(entries.size() == 3 + 12);
    const auto at = [&](std::size_t i) -> const Collector::Entry& { return entries[3 + i]; };
    const auto is_msg = [&](std::size_t i, AsstMsg msg) {
        return at(i).msg == static_cast<AsstMsgId>(msg);
    };

    // 链 1（Fight）：Start → SanityBeforeStage/FightTimes/StageDrops 精选脚本 → Completed
    REQUIRE(is_msg(0, AsstMsg::TaskChainStart));
    CHECK(at(0).details["taskchain"] == "Fight");
    CHECK(at(0).details["taskid"] == fight);
    CHECK(at(0).details["uuid"] == "STUB-DEVICE");
    REQUIRE(is_msg(1, AsstMsg::SubTaskStart));
    CHECK(at(1).details["subtask"] == "ProcessTask");
    CHECK(at(1).details["details"]["task"] == "StartButton2");
    REQUIRE(is_msg(2, AsstMsg::SubTaskExtraInfo));
    CHECK(at(2).details["what"] == "SanityBeforeStage");
    REQUIRE(is_msg(3, AsstMsg::SubTaskExtraInfo));
    CHECK(at(3).details["what"] == "FightTimes");
    REQUIRE(is_msg(4, AsstMsg::SubTaskExtraInfo));
    CHECK(at(4).details["what"] == "StageDrops");
    REQUIRE(is_msg(5, AsstMsg::SubTaskCompleted));
    CHECK(at(5).details["details"]["task"] == "StartButton2");
    REQUIRE(is_msg(6, AsstMsg::TaskChainCompleted));
    CHECK(at(6).details["taskchain"] == "Fight");

    // 链 2（Award）：Start → (SubTaskStart, SubTaskCompleted) → Completed
    REQUIRE(is_msg(7, AsstMsg::TaskChainStart));
    CHECK(at(7).details["taskchain"] == "Award");
    REQUIRE(is_msg(8, AsstMsg::SubTaskStart));
    REQUIRE(is_msg(9, AsstMsg::SubTaskCompleted));
    REQUIRE(is_msg(10, AsstMsg::TaskChainCompleted));

    // 收尾：AllTasksCompleted（末链名 + finished_tasks 全集，Assistant.cpp:731）
    REQUIRE(is_msg(11, AsstMsg::AllTasksCompleted));
    CHECK(at(11).details["taskchain"] == "Award");
    CHECK(at(11).details["finished_tasks"]
        == nlohmann::json::array({ fight, award }));

    // 终态：running 复位、连接保持
    CHECK(eventually_true([&] { return !stub.running(); }));
    CHECK(stub.connected());
    CHECK(stub.screencap(false).has_value());
}

// ---- stop 中断 ----

TEST_CASE("stop 中断契约：SubTaskStopped + TaskChainStopped，无 AllTasksCompleted，剩余链丢弃")
{
    Collector collector;
    core::CoreStub stub(collector.callbacks(), fast_stub());
    connect_stub(stub, collector);
    REQUIRE(stub.append_task("Fight", nlohmann::json { }) == 1);
    REQUIRE(stub.append_task("Award", nlohmann::json { }) == 2);

    REQUIRE(stub.start());
    // 等第一链进入原子任务再停（保证 stop 打在运行中）
    REQUIRE(collector.wait_for_msg(AsstMsg::SubTaskStart));
    REQUIRE(stub.stop());

    REQUIRE(collector.wait_for_msg(AsstMsg::TaskChainStopped));
    // stop 生效后 running 复位（异步：以事件 + 轮询双确认）
    CHECK(eventually_true([&] { return !stub.running(); }));

    // 负向断言：等待充分超窗口（步进 1ms，100ms = 100x 余量）后，
    // 无 AllTasksCompleted、无第二链 TaskChainStart（剩余链已丢弃）
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    const auto entries = collector.entries();
    const auto any_of = [&](AsstMsg msg) {
        return std::any_of(entries.begin(), entries.end(),
            [&](const Collector::Entry& e) { return e.msg == static_cast<AsstMsgId>(msg); });
    };
    CHECK_FALSE(any_of(AsstMsg::AllTasksCompleted)); // 手动 Stop 不发 completed（core :716-728）
    bool second_chain = false;
    for (const auto& e : entries) {
        if (e.msg == static_cast<AsstMsgId>(AsstMsg::TaskChainStart)
            && e.details["taskchain"] == "Award") {
            second_chain = true;
        }
    }
    CHECK_FALSE(second_chain); // 剩余链被丢弃，不再回放

    // stop 不断开连接；停止后再 stop 无效果
    CHECK(stub.connected());
    CHECK_FALSE(stub.stop());
}

TEST_CASE("clear_tasks 契约：空闲清空待跑队列，运行中拒绝，不影响连接")
{
    Collector collector;
    core::CoreStub stub(collector.callbacks(), fast_stub());
    REQUIRE(stub.load(core::CorePaths { }).ok);
    CHECK(stub.clear_tasks()); // 已装载空闲态清空恒成功
    CHECK_FALSE(stub.start()); // 未连接

    connect_stub(stub, collector);
    REQUIRE(stub.append_task("Fight", nlohmann::json { }) > 0);
    CHECK(stub.clear_tasks());
    CHECK_FALSE(stub.start()); // 队列已清空
    CHECK(stub.connected());

    REQUIRE(stub.append_task("Fight", nlohmann::json { }) > 0);
    REQUIRE(stub.start());
    CHECK_FALSE(stub.clear_tasks()); // 运行中拒绝（不干扰 stop 语义）
    REQUIRE(stub.stop());
    REQUIRE(collector.wait_for_msg(AsstMsg::TaskChainStopped));
    CHECK(eventually_true([&] { return !stub.running(); }));
    CHECK(stub.connected());
    CHECK(stub.clear_tasks()); // 停止后再次清空幂等
}

// ---- screencap ----

TEST_CASE("CoreNative：慢截图期间状态查询可用，断连等待刷新和取图完成后再重建句柄")
{
    using namespace std::chrono_literals;
    const TempDir tmp;
    std::binary_semaphore paused { 0 };
    core::CoreNative native({ [&](AsstMsgId, std::string_view) { paused.release(); } });
    const auto result = native.load({ MAAWEB_SLOW_CORE_PATH, tmp.path, tmp.path });
    REQUIRE_MESSAGE(result.ok, result.detail);
    REQUIRE(native.async_connect({ "adb", "fake" }) > 0);
    REQUIRE(native.connected());

    auto image = std::async(std::launch::async, [&] { return native.screencap(); });
    REQUIRE(paused.try_acquire_for(5s)); // AsstAsyncScreencap(block=1)
    std::promise<void> disconnecting;
    auto disconnected = std::async(std::launch::async, [&] {
        disconnecting.set_value();
        return native.disconnect();
    });
    disconnecting.get_future().wait();
    const auto resume = [&] {
        CHECK(native.connected());
        CHECK_FALSE(native.running());
        CHECK(disconnected.wait_for(0s) == std::future_status::timeout);
        REQUIRE(native.set_instance_option(core::InstanceOptionKey::TouchMode, "resume"));
    };
    resume();
    REQUIRE(paused.try_acquire_for(5s)); // AsstGetImage 仍须持有原句柄
    resume();
    const auto bytes = image.get();
    REQUIRE(bytes.has_value());
    CHECK(*bytes == std::vector<std::uint8_t> { 0x89 });
    CHECK(disconnected.get());
    CHECK_FALSE(native.connected());
    CHECK_FALSE(native.screencap().has_value());
}

TEST_CASE("disconnect 契约：空闲已连接可断开并清空待跑队列；未连接/运行中拒绝")
{
    Collector collector;
    core::CoreStub stub(collector.callbacks(), fast_stub());
    CHECK_FALSE(stub.disconnect()); // 未装载

    connect_stub(stub, collector);
    REQUIRE(stub.append_task("StartUp", nlohmann::json::object()) > 0);
    CHECK(stub.disconnect());
    CHECK_FALSE(stub.connected());
    CHECK_FALSE(stub.disconnect()); // 未连接

    // 待跑队列随断开清空：重连后直接 start 拒绝
    REQUIRE(collector.wait_for(3));
    REQUIRE(stub.async_connect({ "adb", "127.0.0.1:5555", "General" }) > 0);
    REQUIRE(collector.wait_for(6));
    REQUIRE(eventually_true([&] { return stub.connected(); }));
    CHECK_FALSE(stub.start());
    CHECK(eventually_true([&] { return !stub.running(); }));

    // 运行中拒绝断开
    REQUIRE(stub.append_task("StartUp", nlohmann::json::object()) > 0);
    REQUIRE(stub.start());
    CHECK(stub.running());
    CHECK_FALSE(stub.disconnect());
    CHECK(stub.connected());
    REQUIRE(stub.stop());
    REQUIRE(collector.wait_for_msg(AsstMsg::TaskChainStopped));
    REQUIRE(eventually_true([&] { return !stub.running(); }));
    CHECK(stub.disconnect());
    CHECK_FALSE(stub.connected());
}

TEST_CASE("screencap 契约：未连接 nullopt；refresh 语义与 AsyncCallInfo 对齐")
{
    Collector collector;
    core::CoreStub stub(collector.callbacks(), fast_stub());
    REQUIRE(stub.load(core::CorePaths { }).ok);
    CHECK_FALSE(stub.screencap().has_value());
    CHECK_FALSE(stub.screencap(false).has_value());
    connect_stub(stub, collector);
    const std::size_t after_connect = collector.entries().size();

    // force_refresh=false：仅读缓存帧，不触发异步调用事件
    const auto cached = stub.screencap(false);
    REQUIRE(cached.has_value());
    REQUIRE(cached->size() >= 8);
    CHECK((*cached)[0] == 0x89);
    CHECK((*cached)[1] == 'P');
    CHECK((*cached)[2] == 'N');
    CHECK((*cached)[3] == 'G');
    CHECK(collector.entries().size() == after_connect);

    // 默认 force_refresh=true：返回 PNG 且产生 Screencap AsyncCallInfo
    const auto image = stub.screencap();
    REQUIRE(image.has_value());
    REQUIRE(image->size() >= 8);
    CHECK((*image)[0] == 0x89);
    CHECK((*image)[1] == 'P');
    CHECK((*image)[2] == 'N');
    CHECK((*image)[3] == 'G');
    REQUIRE(collector.wait_for(after_connect + 1));
    const auto entries = collector.entries();
    REQUIRE(entries.size() == after_connect + 1);
    const auto& event = entries.back();
    CHECK(event.msg == static_cast<AsstMsgId>(AsstMsg::AsyncCallInfo));
    CHECK(event.details["what"] == "Screencap");
    CHECK(event.details["details"]["ret"] == true);
    CHECK(event.details["async_call_id"].get<core::AsyncCallId>() > 0);
}

// ---- core 目录探测（002 条目③前半，Native 轮复用）----

TEST_CASE("core 目录探测：齐备命中 / 缺件清单 / 人读修复指引")
{
    namespace fs = std::filesystem;
    const TempDir tmp;
    const auto& base = tmp.path;
    fs::create_directories(base / "hit" / "resource");
    fs::create_directory(base / "no-res");
    fs::create_directory(base / "empty");
    for (const auto* dir : { "hit", "no-res" }) {
        REQUIRE(std::ofstream(base / dir / core::kCoreLibName).is_open());
    }

    // 命中：lib + resource/ 齐备（lib_path = dir / 平台库名，Native 装载直接消费）
    const auto hit = core::probe_core_dir({ base / "hit" });
    CHECK(hit.found);
    CHECK(hit.dir == base / "hit");
    CHECK(hit.lib_path == base / "hit" / core::kCoreLibName);

    // 缺 resource：给出具体缺失描述
    const auto no_res = core::probe_core_dir({ base / "no-res" });
    CHECK_FALSE(no_res.found);
    CHECK(no_res.detail.find("resource/") != std::string::npos);
    CHECK(no_res.detail.find("no-res") != std::string::npos);

    // 候选链：逐个检查，命中即止
    const auto chained = core::probe_core_dir({ base / "empty", base / "no-res", base / "hit" });
    CHECK(chained.found);
    CHECK(chained.dir == base / "hit");

    // 全未命中：人读指引含修复路径（--core-dir / MAA_CORE_DIR）
    const auto none = core::probe_core_dir({ base / "empty", base / "nonexistent" });
    CHECK_FALSE(none.found);
    CHECK(none.detail.find(core::kCoreLibName) != std::string::npos);
    CHECK(none.detail.find("nonexistent") != std::string::npos);
    CHECK(none.detail.find("--core-dir") != std::string::npos);

    // 空候选链：不炸，给出指引
    const auto empty = core::probe_core_dir({ });
    CHECK_FALSE(empty.found);
    CHECK_FALSE(empty.detail.empty());
}

TEST_CASE("Native 契约（安全子集）：装载/版本/选项值域/任务校验/连接失败异步回传"
    * doctest::test_suite("native"))
{
    const auto probe = core::probe_core_dir({ maaweb::test::native_core_dir().value() });
    REQUIRE_MESSAGE(probe.found, probe.detail);

    // 先声明 user_dir，确保在 Native 实例销毁后再清理 debug/ 和 cache/。
    const TempDir user_dir;
    Collector collector;
    core::CoreNative native(collector.callbacks());
    const core::CoreLoadResult result
        = native.load(core::CorePaths { probe.lib_path, probe.dir, user_dir.path });
    REQUIRE_MESSAGE(result.ok, result.detail);

    // 装载/版本：真版本串（AsstGetVersion，如 "v5.x.x"），非空且区别于假体标识
    CHECK_FALSE(native.version().empty());
    CHECK(native.version() != "stub");
    CHECK_FALSE(native.connected());
    CHECK_FALSE(native.running());
    CHECK_FALSE(native.screencap().has_value()); // 未连接无缓存帧（AsstGetImage → 空 → nullopt）
    CHECK_FALSE(native.stop()); // 非运行中 stop 无效果（适配器契约对齐 Stub）

    // 选项值域由真 core 拒绝（Assistant.cpp:176-259：白名单外 Log.error + false）
    CHECK(native.set_instance_option(core::InstanceOptionKey::TouchMode, "adb"));
    CHECK(native.set_instance_option(core::InstanceOptionKey::TouchMode, "MaaFw"));
    // 归位 adb：MaaFw 连接期会走 MaaLinuxControlUnit 路径（extras 不齐即异常路径）
    CHECK(native.set_instance_option(core::InstanceOptionKey::TouchMode, "adb"));
    CHECK(native.set_instance_option(core::InstanceOptionKey::ClientType, "Official"));
    CHECK_FALSE(native.set_instance_option(core::InstanceOptionKey::TouchMode, "OpenTouch"));
    CHECK_FALSE(native.set_instance_option(static_cast<core::InstanceOptionKey>(99), "x"));

    // extras 契约：对象透传受理；空名/非对象在适配器层拦截（core 对非对象行为未定义）。
    // name 取 "UnitTestExtras"：非 touch mode 取值，连接期不会被消费（真值名
    // 会触发对应 control-unit 装配，留给手动冒烟）
    CHECK(native.set_connection_extras(
        "UnitTestExtras", nlohmann::json { { "control_unit", "MaaLinuxControlUnit" } }));
    CHECK_FALSE(native.set_connection_extras("", nlohmann::json::object()));
    CHECK_FALSE(native.set_connection_extras("MaaFw", nlohmann::json::array()));

    check_task_params_contract(native);

    // 连接失败异步回传：假 adb 路径受理（id>0）→ 回调流 AsyncCallInfo
    // （what=Connect、async_call_id 关联、details.ret=false）——无需真实设备
    const auto call_id = native.async_connect({ "/nonexistent/adb", "127.0.0.1:5555", "General" });
    REQUIRE(call_id > 0);
    REQUIRE(collector.wait_for_msg(AsstMsg::AsyncCallInfo, std::chrono::milliseconds(30000)));
    bool connect_result_seen = false;
    for (const auto& entry : collector.entries()) {
        if (entry.msg == static_cast<AsstMsgId>(AsstMsg::AsyncCallInfo)
            && entry.details.value("what", "") == "Connect") {
            connect_result_seen = true;
            CHECK(entry.details["async_call_id"] == call_id);
            CHECK(entry.details["details"]["ret"] == false);
        }
    }
    CHECK(connect_result_seen);
    CHECK_FALSE(native.connected());
}
