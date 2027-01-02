// Stub 回放覆盖连接和任务生命周期；真实 core 安全子集由 MAAWEB_TEST_CORE_DIR 启用。
// Native 的设备连接与任务执行留给手动冒烟。
#include "copilot/copilot_store.h"
#include "core/core_native.h"
#include "core/core_paths.h"
#include "core/core_stub.h"
#include "core/load_diagnostics.h"
#include "core/maa_core_adapter.h"
#include "recognition/recognition_store.h"
#include "resources/stage_catalog.h"
#include "tasks/fight.h"
#include "tasks/task_queue.h"
#include "test_util.h"
#include "util/path_encoding.h"

#include <doctest/doctest.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <fstream>
#include <future>
#include <mutex>
#include <semaphore>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

namespace core = maaweb::webui::core;

using core::AsstMsg;
using core::AsstMsgId;
using maaweb::test::Collector;
using maaweb::test::connect_stub;
using maaweb::test::eventually_true;
using maaweb::test::fast_stub;
using maaweb::test::TempDir;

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
    CHECK(adapter.append_task("Depot", json::object()) > 0);
    CHECK(adapter.append_task("OperBox", json::object()) > 0);
    auto calc = maaweb::webui::recognition::recruit_params();
    maaweb::webui::tasks::apply_derived_task_params("Recruit", calc, "Official");
    CHECK(adapter.append_task("Recruit", calc) > 0);

    // 公招参数在未连接、未启动时即可通过真实 core 验证，避免消耗许可。
    json recruit = {
        { "select", { 4 } },
        { "confirm", { 3, 4 } },
        { "times", 4 },
        { "refresh", true },
        { "force_refresh", true },
        { "set_time", true },
        { "expedite", false },
        { "extra_tags_mode", 0 },
        { "server", "CN" },
        { "first_tags", { "输出" } },
        { "preserve_tags", { "支援机械" } },
        { "level3_recruitment_permit_reserve", 8 },
        { "recruitment_time", { { "3", 460 }, { "4", 530 }, { "5", 540 }, { "6", 540 } } },
    };
    const auto recruit_id = adapter.append_task("Recruit", recruit);
    REQUIRE(recruit_id > 0);
    for (const auto* key : { "select", "confirm", "first_tags", "preserve_tags" }) {
        recruit[key] = json::array();
    }
    recruit["level3_recruitment_permit_reserve"] = 0;
    CHECK(adapter.set_task_params(recruit_id, recruit));

    // 月度兑换依赖专用商店资源。只追加和修改未启动的任务，不执行兑换。
    const auto award = maaweb::webui::tasks::validate_task_entry(json::parse(R"({
        "type":"Award","params":{
            "green_ticket_floor1":true,"green_ticket_floor2_headhunting_permit":true,
            "green_ticket_floor2_recruitment_permit":true,"yellow_ticket_headhunting_permit":true,
            "yellow_ticket_module_data_block":true,"red_ticket_module_data_block":true
        }
    })"));
    REQUIRE(award.ok);
    auto tickets = award.normalized.at("params");
    const auto award_id = adapter.append_task("Award", tickets);
    REQUIRE(award_id > 0);
    tickets["yellow_ticket_headhunting_permit"] = false;
    CHECK(adapter.set_task_params(award_id, tickets));

    // 使用真实的选关与库存换算路径，仅追加、改参，不连接设备。
    const json fight = json::parse(R"({"params":{"stage":"1-7","series":0,"times":1},
        "gui":{"fight":{"inventory_target":{"id":"30013","count":100}}}})");
    const auto stages = maaweb::webui::resources::StageCatalog({ }, [] { return "Official"; }).snapshot();
    const auto run = maaweb::webui::tasks::resolve_fight(fight, stages,
        { { "available", true }, { "items", { { "30013", 36 } } } });
    auto actual = fight.at("params");
    run.apply(actual);
    maaweb::webui::tasks::apply_derived_task_params("Fight", actual, "Official");
    REQUIRE(actual.at("drops").at("30013") == 64);
    const auto fight_id = adapter.append_task("Fight", actual);
    REQUIRE(fight_id > 0);
    actual["series"] = 1;
    actual["medicine_expire_days"] = 2;
    CHECK(adapter.set_task_params(fight_id, actual));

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

TEST_CASE("Stub：装载前连接提交失败，装载后有版本信息且初始空闲")
{
    core::CoreStub stub(core::CoreCallbacks { }, fast_stub());
    CHECK(stub.async_connect({ "adb", "127.0.0.1:5555", "General" }) <= core::kInvalidAsyncCallId);
    REQUIRE(stub.load(core::CorePaths { }).ok);
    CHECK_FALSE(stub.version().empty());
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
    CHECK(result.detail.find(maaweb::webui::util::path_to_utf8(lib)) != std::string::npos);
#if defined(_WIN32)
    CHECK(result.detail.find("GetLastError=") != std::string::npos);
#else
    CHECK(result.detail.find("dlopen 失败") != std::string::npos);
    CHECK(result.detail.find("无法加载依赖库") == std::string::npos);
#endif
}

TEST_CASE("core 装载诊断：Win32 保留错误码与系统文本，按错误码给出修复建议")
{
    const auto missing = core::windows_load_error(126, "找不到指定的模块。\r\n");
    CHECK(missing.find("GetLastError=126") != std::string::npos);
    CHECK(missing.find("找不到指定的模块。") != std::string::npos);
    CHECK(missing.find_first_of("\r\n") == std::string::npos);
    CHECK(missing.find("VCRedist 2015+ x64") != std::string::npos);
    CHECK(missing.find("onnxruntime") != std::string::npos);
    CHECK(core::windows_load_error(193, "").find("x64 / arm64") != std::string::npos);
    CHECK(core::windows_load_error(127, "").find("入口点") != std::string::npos);
    CHECK(core::windows_load_error(1114, "").find("初始化失败") != std::string::npos);

    const auto unknown = core::windows_load_error(9999, "");
    CHECK(unknown.find("GetLastError=9999") != std::string::npos);
    CHECK(unknown.find("检查依赖 DLL") != std::string::npos);
}

TEST_CASE("core 装载诊断：保留 dlerror 原文，定位缺失的库名和版本号")
{
    constexpr std::string_view glibc
        = "libopencv_world4.so.412: cannot open shared object file: No such file or directory";
    const auto linux_error = core::posix_load_error(glibc);
    CHECK(linux_error.find(glibc) != std::string::npos);
    CHECK(linux_error.find("无法加载依赖库 libopencv_world4.so.412") != std::string::npos);
    CHECK(linux_error.find("ldd libMaaCore.so") != std::string::npos);
    const auto musl = core::posix_load_error(
        "Error loading shared library libMaaUtils.so: No such file or directory (needed by /tmp/libMaaCore.so)");
    CHECK(musl.find("无法加载依赖库 libMaaUtils.so") != std::string::npos);

    constexpr std::string_view dyld = "dlopen(/tmp/libMaaCore.dylib, 0x0002): Library not loaded: "
                                      "@rpath/libonnxruntime.1.dylib\n  Referenced from: /tmp/libMaaCore.dylib\n"
                                      "  Reason: image not found";
    const auto mac_error = core::posix_load_error(dyld);
    CHECK(mac_error.find(dyld) != std::string::npos);
    CHECK(mac_error.find("无法加载依赖库 libonnxruntime.1.dylib") != std::string::npos);
    CHECK(mac_error.find("otool -L") != std::string::npos);
}

TEST_CASE("core 装载诊断：权限、符号、架构错误不误报为缺库")
{
    for (const auto* message : {
             "libMaaUtils.so: cannot open shared object file: Permission denied",
             "/tmp/libMaaCore.so: undefined symbol: Foo",
             "libstdc++.so.6: version 'GLIBCXX_3.4.30' not found (required by libMaaCore.so)",
             "libMaaCore.so: wrong ELF class: ELFCLASS32",
             "Library not loaded: @rpath/libFoo.dylib\n  Reason: incompatible architecture",
         }) {
        const auto detail = core::posix_load_error(message);
        CHECK(detail.find(message) != std::string::npos);
        CHECK(detail.find("无法加载依赖库") == std::string::npos);
    }
    CHECK(core::posix_load_error("wrong ELF class: ELFCLASS32").find("架构") != std::string::npos);
    CHECK(core::posix_load_error("").find("未知原因") != std::string::npos);
}

// ---- 连接 ----

TEST_CASE("Stub：连接成功时 UuidGot 与 Connected 指向同一设备")
{
    Collector collector;
    core::CoreStub stub(collector.callbacks(), fast_stub());
    REQUIRE(stub.load(core::CorePaths { }).ok);

    connect_stub(stub, collector);
    std::string uuid;
    bool connected = false;
    for (const auto& entry : collector.entries()) {
        if (entry.msg != static_cast<AsstMsgId>(AsstMsg::ConnectionInfo)) {
            continue;
        }
        if (entry.details.at("what") == "UuidGot") {
            uuid = entry.details.at("details").at("uuid").get<std::string>();
            CHECK(entry.details.at("details").at("adb") == "adb");
        } else if (entry.details.at("what") == "Connected") {
            REQUIRE_FALSE(uuid.empty());
            CHECK(entry.details.at("uuid") == uuid);
            connected = true;
        }
    }
    CHECK(connected);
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

TEST_CASE("Stub：模拟连接失败时报告原因并回传 AsyncCallInfo(ret=false)")
{
    Collector collector;
    core::CoreStub stub(collector.callbacks(), fast_stub());
    REQUIRE(stub.load(core::CorePaths { }).ok);

    const auto call_id = stub.async_connect(
        { "adb", std::string(core::kStubFailAddress), "General" });
    REQUIRE(call_id > 0);
    const auto result = collector.wait_for_async_result(call_id);
    REQUIRE(result.has_value());
    CHECK(result->at("what") == "Connect");
    CHECK(result->at("details").at("ret") == false);
    const auto entries = collector.entries();
    const auto failed = std::ranges::find_if(entries, [](const auto& entry) {
        return entry.msg == static_cast<AsstMsgId>(AsstMsg::ConnectionInfo)
            && entry.details.at("what") == "ConnectFailed";
    });
    REQUIRE(failed != entries.end());
    CHECK_FALSE(failed->details.at("why").get<std::string>().empty());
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
    CHECK(stub.connected());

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
    REQUIRE(stub.load(core::CorePaths { }).ok);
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

// ---- 连接附加配置 ----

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
    REQUIRE(stub.load(core::CorePaths { }).ok);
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

TEST_CASE("Stub：set_task_params 运行中受理，停止后拒绝")
{
    Collector collector;
    core::CoreStub stub(collector.callbacks(),
        core::StubConfig { std::chrono::milliseconds(100) });
    REQUIRE(stub.load(core::CorePaths { }).ok);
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

TEST_CASE("Stub：start 额外拒绝未连接或空队列")
{
    Collector collector;
    core::CoreStub stub(collector.callbacks(), fast_stub());
    REQUIRE(stub.load(core::CorePaths { }).ok);
    REQUIRE(stub.append_task("Fight", nlohmann::json { }) > 0);
    CHECK_FALSE(stub.start()); // 未连接
    connect_stub(stub, collector);
    REQUIRE(stub.clear_tasks());
    CHECK_FALSE(stub.start()); // 已连接，队列为空
}

// ---- 全流程 ----

TEST_CASE("Stub 回放：任务按提交顺序开始和完成，最终报告所有已完成的任务 ID")
{
    Collector collector;
    core::CoreStub stub(collector.callbacks(), fast_stub());
    REQUIRE(stub.load(core::CorePaths { }).ok);
    connect_stub(stub, collector);

    const auto fight = stub.append_task("Fight", nlohmann::json { });
    const auto award = stub.append_task("Award", nlohmann::json { });
    REQUIRE(fight > 0);
    REQUIRE(award > 0);
    REQUIRE(fight != award);

    REQUIRE(stub.start());
    CHECK(stub.running());

    REQUIRE(collector.wait_for_msg(AsstMsg::AllTasksCompleted));
    std::vector<std::pair<AsstMsg, core::TaskId>> lifecycle;
    for (const auto& entry : collector.entries()) {
        const auto msg = static_cast<AsstMsg>(entry.msg);
        if (msg == AsstMsg::AllTasksCompleted) {
            CHECK(entry.details.at("finished_tasks") == nlohmann::json::array({ fight, award }));
            break;
        }
        if (msg == AsstMsg::TaskChainStart || msg == AsstMsg::TaskChainCompleted) {
            const auto id = entry.details.at("taskid").get<core::TaskId>();
            CHECK(entry.details.at("taskchain") == (id == fight ? "Fight" : "Award"));
            lifecycle.emplace_back(msg, id);
        }
    }
    CHECK(lifecycle == decltype(lifecycle) {
        { AsstMsg::TaskChainStart, fight }, { AsstMsg::TaskChainCompleted, fight },
        { AsstMsg::TaskChainStart, award }, { AsstMsg::TaskChainCompleted, award } });

    // 终态：running 复位、连接保持
    CHECK(eventually_true([&] { return !stub.running(); }));
    CHECK(stub.connected());
    CHECK(stub.screencap(false).has_value());
}

// ---- stop 中断 ----

TEST_CASE("Stub：stop 中断当前链，无 AllTasksCompleted，剩余链丢弃")
{
    Collector collector;
    core::CoreStub stub(collector.callbacks(), fast_stub());
    REQUIRE(stub.load(core::CorePaths { }).ok);
    connect_stub(stub, collector);
    REQUIRE(stub.append_task("Fight", nlohmann::json { }) > 0);
    REQUIRE(stub.append_task("Award", nlohmann::json { }) > 0);

    REQUIRE(stub.start());
    // 等第一链进入原子任务再停（保证 stop 打在运行中）
    REQUIRE(collector.wait_for_msg(AsstMsg::SubTaskStart));
    REQUIRE(stub.stop());

    REQUIRE(collector.wait_for_msg(AsstMsg::TaskChainStopped));
    // stop 生效后 running 复位（异步：以事件 + 轮询双确认）
    REQUIRE(eventually_true([&] { return !stub.running(); }));
    const auto entries = collector.entries();
    const auto any_of = [&](AsstMsg msg) {
        return std::any_of(entries.begin(), entries.end(),
            [&](const Collector::Entry& e) { return e.msg == static_cast<AsstMsgId>(msg); });
    };
    CHECK_FALSE(any_of(AsstMsg::AllTasksCompleted)); // 对齐 Assistant::working_proc 的手动停止路径。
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

TEST_CASE("Stub：clear_tasks 空闲清空待跑队列，运行中拒绝，不影响连接")
{
    Collector collector;
    core::CoreStub stub(collector.callbacks(), fast_stub());
    REQUIRE(stub.load(core::CorePaths { }).ok);
    CHECK(stub.clear_tasks()); // 已装载空闲态清空恒成功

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
    const auto result = native.load(
        { maaweb::webui::util::utf8_to_path(MAAWEB_SLOW_CORE_PATH), tmp.path, tmp.path });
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

TEST_CASE("Stub：disconnect 空闲已连接可断开并清空待跑队列；未连接/运行中拒绝")
{
    Collector collector;
    core::CoreStub stub(collector.callbacks(), fast_stub());
    CHECK_FALSE(stub.disconnect()); // 未装载
    REQUIRE(stub.load(core::CorePaths { }).ok);

    connect_stub(stub, collector);
    REQUIRE(stub.append_task("StartUp", nlohmann::json::object()) > 0);
    CHECK(stub.disconnect());
    CHECK_FALSE(stub.connected());
    CHECK_FALSE(stub.disconnect()); // 未连接

    // 待跑队列随断开清空：重连后直接 start 拒绝
    connect_stub(stub, collector);
    CHECK_FALSE(stub.start());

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

// ---- core 目录探测 ----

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

    CHECK_FALSE(native.version().empty());
    CHECK_FALSE(native.connected());
    CHECK_FALSE(native.running());
    CHECK_FALSE(native.screencap().has_value()); // 未连接无缓存帧（AsstGetImage → 空 → nullopt）
    CHECK_FALSE(native.stop()); // 非运行中 stop 无效果（适配器契约对齐 Stub）

    // 由 Assistant::set_instance_option 校验选项键和触控模式。
    CHECK(native.set_instance_option(core::InstanceOptionKey::TouchMode, "adb"));
    CHECK(native.set_instance_option(core::InstanceOptionKey::TouchMode, "MaaFw"));
    // 归位 adb：MaaFw 连接期会走 MaaLinuxControlUnit 路径（extras 不齐即异常路径）
    CHECK(native.set_instance_option(core::InstanceOptionKey::TouchMode, "adb"));
    CHECK(native.set_instance_option(core::InstanceOptionKey::ClientType, "Official"));
    CHECK_FALSE(native.set_instance_option(core::InstanceOptionKey::TouchMode, "OpenTouch"));
    CHECK_FALSE(native.set_instance_option(static_cast<core::InstanceOptionKey>(99), "x"));

    // 使用与本次连接的配置名和触控模式均无关的名称，仅验证对象透传和适配器拦截。
    CHECK(native.set_connection_extras(
        "UnitTestExtras", nlohmann::json { { "control_unit", "MaaLinuxControlUnit" } }));
    CHECK_FALSE(native.set_connection_extras("", nlohmann::json::object()));
    CHECK_FALSE(native.set_connection_extras("MaaFw", nlohmann::json::array()));

    check_task_params_contract(native);

    // 三类单作业在 append 阶段即读取文件。仅校验解析，不启动任务或操作设备。
    for (const auto* content : {
             R"({"stage_name":"main_01-07","actions":[{"type":"SpeedUp"}]})",
             R"({"stage_name":"mem_12fce_1","actions":[]})",
             R"({"type":"SSS","stage_name":"保全","tool_men":{},"stages":[{"stage_name":"lt_01_01","draw_as_possible":true,"strategies":[]}]})",
         }) {
        CAPTURE(content);
        const auto result = maaweb::webui::copilot::upload(user_dir.path, "test.json", content);
        REQUIRE(result.ok());
        const auto path = maaweb::webui::util::path_to_utf8(result.job.path);
        CHECK(native.append_task(result.job.task_type, { { "filename", path } }) > 0);
        REQUIRE(native.clear_tasks());
    }

    // 连接失败异步回传：假 adb 路径受理（id>0）→ 回调流 AsyncCallInfo
    // （what=Connect、async_call_id 关联、details.ret=false）——无需真实设备
    const auto call_id = native.async_connect({ "/nonexistent/adb", "127.0.0.1:5555", "General" });
    REQUIRE(call_id > 0);
    const auto failed = collector.wait_for_async_result(call_id, std::chrono::seconds(30));
    REQUIRE(failed.has_value());
    CHECK(failed->at("what") == "Connect");
    CHECK(failed->at("details").at("ret") == false);
    CHECK_FALSE(native.connected());
}

TEST_CASE("Stub：Mall 和 Award 按实际参数回放，各商店结果可独立指定")
{
    using Json = nlohmann::json;
    auto config = fast_stub();
    using enum core::StubConfig::Exchange;
    const char* green = "MonthlyGreenTicketCompleted";
    const char* yellow = "MonthlyYellowTicketCompleted";
    const char* red = "MonthlyRedTicketCompleted";
    SUBCASE("正常回放") { }
    SUBCASE("凭证不足")
    {
        config.green = config.yellow = config.red = Underfunded;
        green = "MonthlyGreenTicketUnderfunded";
        yellow = "MonthlyYellowTicketUnderfunded";
        red = "MonthlyRedTicketUnderfunded";
    }
    SUBCASE("绿票不足，黄票余额识别失败，红票成功")
    {
        config.green = Underfunded;
        config.yellow_balance_unrecognized = true;
        green = "MonthlyGreenTicketUnderfunded";
        yellow = "MonthlyYellowTicketBalanceUnrecognized";
    }

    Collector collector;
    core::CoreStub stub(collector.callbacks(), config);
    REQUIRE(stub.load({ }).ok);
    connect_stub(stub, collector);
    std::vector<std::string> expected;
    const auto append = [&](const char* type, const Json& params, const char* node) {
        REQUIRE(stub.append_task(type, params) > 0);
        if (node)
            expected.emplace_back(node);
    };
    append("Mall", Json::object(), "VisitLimited");
    append("Mall", { { "visit_friends", false } }, nullptr);
    append("Mall", { { "visit_friends", false }, { "credit_fight", true } }, "StageDrops-Stars-3");
    append("Award", Json::object(), nullptr);
    for (const auto* key : { "green_ticket_floor1", "green_ticket_floor2_headhunting_permit",
             "green_ticket_floor2_recruitment_permit" })
        append("Award", { { key, true } }, green);
    for (const auto* key : { "yellow_ticket_headhunting_permit", "yellow_ticket_module_data_block" })
        append("Award", { { key, true } }, yellow);
    append("Award", { { "red_ticket_module_data_block", true } }, red);
    REQUIRE(stub.start());
    REQUIRE(collector.wait_for_msg(AsstMsg::AllTasksCompleted));
    std::vector<std::string> actual;
    for (const auto& entry : collector.entries()) {
        if (entry.msg != static_cast<AsstMsgId>(AsstMsg::SubTaskCompleted))
            continue;
        CHECK(entry.details.at("subtask") == "ProcessTask");
        const auto& task = entry.details.at("details").at("task");
        if (task != "AwardBegin")
            actual.push_back(task.get<std::string>());
    }
    CHECK(actual == expected);
}
