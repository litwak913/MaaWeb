// 自动连接→启动协调器契约测试：
// 保存配置解析、同步提交拒绝、连接成功后续跑队列、分阶段上报 start_failed、连接中取消。
#include "bus/event_bus.h"
#include "bus/event_normalizer.h"
#include "config/config_store.h"
#include "core/core_stub.h"
#include "http/http_api.h"
#include "main/paths.h"
#include "resources/infrast_plan_store.h"
#include "resources/stage_catalog.h"
#include "schedule/game_calendar.h"
#include "schedule/records.h"
#include "tasks/connect_request.h"
#include "tasks/queue_control.h"
#include "tasks/record_writer.h"
#include "tasks/start_coordinator.h"
#include "tasks/task_queue.h"
#include "tasks/task_run_tracker.h"
#include "test_util.h"
#include "util/path_encoding.h"

#include <doctest/doctest.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <semaphore>
#include <string>
#include <utility>
#include <vector>

namespace {

namespace core = maaweb::webui::core;
namespace tasks = maaweb::webui::tasks;
namespace cfg = maaweb::webui::config;
namespace bus = maaweb::webui::bus;
namespace http = maaweb::webui::http;

using maaweb::test::eventually_true;
using maaweb::test::TempDir;

struct RecordingStub : public core::CoreStub {
    using CoreStub::CoreStub;

    enum class Fault {
        None,
        Extras,
        Connect,
        PauseConnect,
        Running,
        Disconnected,
        AppendAward,
        AppendCopilot,
        Start
    };
    Fault fault = Fault::None;
    mutable std::mutex mutex;
    std::vector<std::string> appended;
    std::vector<nlohmann::json> appended_params;
    std::vector<nlohmann::json> updated_params;
    nlohmann::json connection_extras = nlohmann::json::object();

    bool set_connection_extras(std::string_view name, const nlohmann::json& extras) override
    {
        connection_extras[name] = extras;
        return fault != Fault::Extras && CoreStub::set_connection_extras(name, extras);
    }

    core::AsyncCallId async_connect(const core::ConnectParams& params) override
    {
        if (fault == Fault::PauseConnect)
            return 1;
        return fault == Fault::Connect ? core::kInvalidAsyncCallId : CoreStub::async_connect(params);
    }

    bool running() const override { return fault == Fault::Running || CoreStub::running(); }
    bool connected() const override
    {
        return fault != Fault::Disconnected && CoreStub::connected();
    }

    core::TaskId append_task(std::string_view type, const nlohmann::json& params) override
    {
        {
            std::lock_guard lock(mutex);
            appended.emplace_back(type);
            appended_params.push_back(params);
        }
        if ((fault == Fault::AppendAward && type == "Award")
            || (fault == Fault::AppendCopilot && type == "Copilot")) {
            return core::kInvalidTaskId;
        }
        return CoreStub::append_task(type, params);
    }

    bool set_task_params(core::TaskId id, const nlohmann::json& params) override
    {
        {
            std::lock_guard lock(mutex);
            updated_params.push_back(params);
        }
        return CoreStub::set_task_params(id, params);
    }

    bool start() override { return fault != Fault::Start && CoreStub::start(); }

    std::vector<std::string> appended_types() const
    {
        std::lock_guard lock(mutex);
        return appended;
    }

    std::vector<nlohmann::json> params_snapshot() const
    {
        std::lock_guard lock(mutex);
        return appended_params;
    }

    std::vector<nlohmann::json> updated_snapshot() const
    {
        std::lock_guard lock(mutex);
        return updated_params;
    }
};

using RecordedEvent = std::pair<std::string, nlohmann::json>;

struct EventLog {
    mutable std::mutex mutex;
    std::vector<RecordedEvent> events;

    bus::EventBus::EventSink sink()
    {
        return [this](const std::string& type, const nlohmann::json& payload) {
            std::lock_guard lock(mutex);
            events.emplace_back(type, payload);
        };
    }

    std::vector<nlohmann::json> by_type(const std::string& type) const
    {
        std::lock_guard lock(mutex);
        std::vector<nlohmann::json> out;
        for (const auto& [event_type, payload] : events) {
            if (event_type == type) {
                out.push_back(payload);
            }
        }
        return out;
    }
};

nlohmann::json connection_doc(const std::string& address)
{
    return nlohmann::json {
        { "adb_path", maaweb::webui::util::path_to_utf8(maaweb::webui::executable_path()) },
        { "address", address },
        { "client_type", "Official" },
        { "touch_mode", "adb" },
    };
}

struct Harness {
    TempDir dir;
    cfg::ConfigStore store;
    tasks::TaskRunTracker tracker;
    EventLog log;
    std::mutex runtime_mutex;
    const std::function<void()> shutdown;
    // 只用本地常驻关卡，默认固定在国服鹰历周一。可在快照取时处模拟并发保存。
    std::function<std::int64_t()> now_ms = [] { return 1798401600000LL; };
    maaweb::webui::resources::StageCatalog stages { { },
        [this] { return cfg::doc_client_type(store.document()); }, [this] { return now_ms(); } };
    // 由测试在构造后注入（基建方案目录依赖 TempDir 路径）；未注入时自定义基建一律拒绝。
    tasks::InfrastPlanResolver infrast_resolver;
    std::unique_ptr<tasks::RecordWriter> writer;
    std::unique_ptr<bus::EventBus> event_bus;
    std::unique_ptr<tasks::StartCoordinator> coordinator;
    std::unique_ptr<core::MaaCoreAdapter> adapter;
    RecordingStub* stub = nullptr;

    explicit Harness(std::chrono::milliseconds step = std::chrono::milliseconds(20),
        bool start_bus = true, const nlohmann::json& legacy_queue = nullptr)
        : Harness(core::StubConfig { step }, bus::system_now_ms, start_bus, legacy_queue)
    {
    }

    Harness(core::StubConfig config, bus::NormalizerClock clock,
        bool start_bus = false, const nlohmann::json& legacy_queue = nullptr)
        : store(dir.path / "maaweb.json")
    {
        if (!legacy_queue.is_null()) {
            auto doc = maaweb::test::make_doc("127.0.0.1", 9527, "token");
            doc["connection"] = connection_doc("127.0.0.1:5555");
            doc["task_queue"] = legacy_queue;
            maaweb::test::write_text(dir.path / "maaweb.json", doc.dump());
        }
        REQUIRE(store.load_and_init().ok);
        event_bus = std::make_unique<bus::EventBus>(log.sink(), nullptr,
            bus::EventNormalizer { std::bind_front(&tasks::TaskRunTracker::observe, &tracker), std::move(clock) });
        bus::EventBus* const bus_ptr = event_bus.get();
        auto owned = std::make_unique<RecordingStub>(
            core::CoreCallbacks { [bus_ptr](core::AsstMsgId msg, std::string_view details) {
                bus_ptr->publish_raw(msg, details);
            } },
            config);
        stub = owned.get();
        adapter = std::move(owned);
        REQUIRE(adapter->load(core::CorePaths { }).ok);
        coordinator = std::make_unique<tasks::StartCoordinator>(
            store, adapter, tracker, runtime_mutex,
            [this](std::string_view filename, std::string& code)
                -> std::optional<tasks::InfrastPlanTarget> {
                if (!infrast_resolver) {
                    code = "infrast_plan_not_found";
                    return std::nullopt;
                }
                return infrast_resolver(filename, code);
            });
        tasks::StartCoordinator* const coordinator_ptr = coordinator.get();
        event_bus->add_listener(
            [coordinator_ptr](const std::string& type, const nlohmann::json& payload) {
                coordinator_ptr->on_event(type, payload);
            });
        coordinator->set_event_publisher(
            [bus_ptr](const std::string& type, const nlohmann::json& payload) {
                bus_ptr->publish(type, payload);
            });
        if (start_bus) {
            event_bus->start();
        }
    }

    ~Harness()
    {
        if (coordinator) {
            coordinator->stop();
        }
        if (adapter) {
            adapter->stop();
            adapter.reset();
        }
        if (event_bus) {
            event_bus->request_stop_and_drain();
            event_bus.reset();
        }
        coordinator.reset();
    }

    maaweb::webui::app::DaemonContext context()
    {
        return { runtime_mutex, store, adapter, tracker, *coordinator, shutdown, stages, dir.path,
            { }, infrast_resolver, [this] { if (writer) writer->flush(); } };
    }

    void start_with_records(tasks::RecordWriter::Commit commit = { })
    {
        writer = commit ? std::make_unique<tasks::RecordWriter>(tracker, std::move(commit))
                        : std::make_unique<tasks::RecordWriter>(store, tracker);
        event_bus->add_listener(std::bind_front(&tasks::RecordWriter::on_event, writer.get()));
        event_bus->start();
        coordinator->start();
        set_connection(connection_doc("127.0.0.1:5555"));
    }

    void set_connection(const nlohmann::json& conn)
    {
        nlohmann::json doc = store.document();
        doc["connection"] = conn;
        REQUIRE(tasks::ConfigUpdate(doc).apply(store).ok);
    }
};

nlohmann::json enabled_queue()
{
    return nlohmann::json::array({
        nlohmann::json {
            { "type", "StartUp" },
            { "enabled", true },
            { "params", nlohmann::json::object() },
        },
        nlohmann::json {
            { "type", "Award" },
            { "enabled", true },
            { "params", nlohmann::json::object() },
        },
    });
}

} // namespace

TEST_CASE("saved_connect_request：缺失/不完整返回 nullopt，全局客户端类型统一读取")
{
    CHECK_FALSE(tasks::saved_connect_request(nlohmann::json::object()).has_value());
    CHECK_FALSE(tasks::saved_connect_request(nlohmann::json { { "connection", { { "adb_path", "adb" } } } })
            .has_value());

    const nlohmann::json doc = {
        { "game", { { "client_type", "YoStarEN" } } },
        { "connection",
            {
                { "adb_path", " adb " },
                { "address", " 127.0.0.1:5555 " },
                { "client_type", "Official" }, // 旧字段与全局冲突时忽略
                { "extras", { { "k", 1 } } },
            } },
    };
    const auto request = tasks::saved_connect_request(doc);
    REQUIRE(request.has_value());
    CHECK(request->adb_path == "adb");
    CHECK(request->address == "127.0.0.1:5555");
    CHECK(request->client_type == "YoStarEN");
    CHECK(request->touch_mode == "minitouch");
    CHECK(request->config == "General");
    REQUIRE(request->extras.has_value());
    CHECK(request->extras->at("k") == 1);

    // 旧配置无 game 块时回退 connection.client_type；连接表单不再必填该字段
    const auto legacy = tasks::saved_connect_request(nlohmann::json {
        { "connection",
            { { "adb_path", "adb" }, { "address", "127.0.0.1:5555" }, { "client_type", "YoStarJP" } } } });
    REQUIRE(legacy.has_value());
    CHECK(legacy->client_type == "YoStarJP");

    const auto default_client = tasks::saved_connect_request(nlohmann::json {
        { "connection", { { "adb_path", "adb" }, { "address", "127.0.0.1:5555" } } } });
    REQUIRE(default_client.has_value());
    CHECK(default_client->client_type == "Official");
}

TEST_CASE("手动与自动连接共用字段校验和默认值")
{
    Harness h;
    http::HttpServerConfig api;
    http::bind_control_api(api, h.context());
    const struct {
        const char* key;
        nlohmann::json value;
        std::string error;
    } cases[] = {
        { "adb_path", "\t ", "missing_field" },
        { "address", "   ", "missing_field" },
        { "touch_mode", 123, "invalid_touch_mode" },
        { "touch_mode", nullptr, "invalid_touch_mode" },
        { "config", false, "invalid_config" },
        { "config", nullptr, "invalid_config" },
        { "extras", nlohmann::json::array(), "invalid_extras" },
    };
    for (const auto& [key, value, error] : cases) {
        auto fields = connection_doc("127.0.0.1:5555");
        fields[key] = value;
        CAPTURE(fields);
        CHECK_FALSE(tasks::saved_connect_request({ { "connection", fields } }).has_value());
        const auto reply = api.connect(fields.dump());
        CHECK(reply.status == 400);
        CHECK(nlohmann::json::parse(reply.body).value("error", "") == error);
    }

    auto fields = connection_doc("127.0.0.1:5555");
    auto invalid = fields;
    invalid["adb_path"] = maaweb::webui::util::path_to_utf8(h.dir.path);
    CHECK(nlohmann::json::parse(api.connect(invalid.dump()).body)["error"] == "invalid_adb_path");
    const auto file = h.dir.path / "invalid.exe";
    invalid["adb_path"] = maaweb::webui::util::path_to_utf8(file);
    CHECK(api.connect(invalid.dump()).status == 400);
    maaweb::test::write_text(file, "not executable");
    CHECK(api.connect(invalid.dump()).status == 400);

    fields["touch_mode"] = " MaaFw\t";
    fields["config"] = " Custom ";
    fields["extras"] = nullptr;
    auto request = tasks::saved_connect_request({ { "connection", fields } });
    REQUIRE(request.has_value());
    CHECK(request->touch_mode == "MaaFw");
    CHECK(request->config == "Custom");
    CHECK_FALSE(request->extras.has_value());
    CHECK(api.connect(fields.dump()).status == 202);

    fields["touch_mode"] = " ";
    fields["config"] = "\r\n";
    fields["extras"] = nlohmann::json::object();
    request = tasks::saved_connect_request({ { "connection", fields } });
    REQUIRE(request.has_value());
    CHECK(request->touch_mode == "minitouch");
    CHECK(request->config == "General");
    CHECK_FALSE(request->extras.has_value());
    CHECK(api.connect(fields.dump()).status == 202);
    CHECK(h.stub->connection_extras.empty());

    fields["touch_mode"] = " MaaFw ";
    fields["extras"] = { { "control_unit", "MaaLinuxControlUnit" } };
    CHECK(api.connect(fields.dump()).status == 202);
    CHECK(h.stub->connection_extras.at("MaaFw") == fields["extras"]);

    fields["config"] = "WSA";
    fields["touch_mode"] = "WsaExtras";
    fields["extras"] = { { "enable", true }, { "enable_input", true } };
    CHECK(api.connect(fields.dump()).status == 202);
    CHECK(h.stub->connection_extras.at("WSA") == fields["extras"]);

    fields["config"] = "ModAVD";
    fields["touch_mode"] = "ModAvdExtras";
    fields["extras"] = { { "root_path", "/emulator" } };
    CHECK(api.connect(fields.dump()).status == 202);
    CHECK(h.stub->connection_extras.at("ModAVD").at("root") == "/emulator");

    fields["config"] = "MuMuEmulator12";
    fields["touch_mode"] = "MumuExtras";
    fields["extras"] = { { "enable", true }, { "emulator_path", "MuMu" } };
    CHECK(api.connect(fields.dump()).status == 202);
    CHECK(h.stub->connection_extras.at("MuMuEmulator12").at("path") == "MuMu");
    CHECK(h.stub->connection_extras.at("MuMuEmulator12").at("touch") == true);

    fields["adb_path"] = "unused-placeholder";
    fields["touch_mode"] = "MaaFw";
    fields["extras"] = { { "control_unit", "MaaLinuxControlUnit" } };
    CHECK(api.connect(fields.dump()).status == 202);
}

TEST_CASE("POST /api/start：自动连接预检与直接启动的错误响应一致，失败定位保留原下标")
{
    Harness h;
    http::HttpServerConfig api;
    http::bind_control_api(api, h.context());
    auto doc = h.store.document();
    doc["task_queue"] = enabled_queue();
    doc["task_queue"][1]["enabled"] = false;
    REQUIRE(tasks::ConfigUpdate(doc).apply(h.store).ok);

    const auto check = [&](const char* body, int status, const nlohmann::json& expected) {
        CAPTURE(body);
        const auto reply = api.start(body);
        CHECK(reply.status == status);
        CHECK(nlohmann::json::parse(reply.body) == expected);
        CHECK_FALSE(h.coordinator->pending());
    };
    const auto check_selection = [&] {
        check(R"({"mode":"once","index":2})", 404,
            { { "error", "task_not_found" }, { "params", { { "index", 2 } } } });
        check(R"({"mode":"from_here","index":1})", 409, { { "error", "no_enabled_tasks" } });
    };
    check_selection();
    check("", 409, { { "error", "connection_not_configured" } });
    REQUIRE(h.stub->async_connect({ "adb", "127.0.0.1:5555" }) > 0);
    REQUIRE(eventually_true([&] { return h.stub->connected(); }));
    check_selection();
    h.stub->fault = RecordingStub::Fault::AppendAward;
    check(R"({"mode":"once","index":1})", 502,
        { { "error", "task_append_failed" }, { "params", { { "index", 1 }, { "type", "Award" } } } });
    h.stub->fault = RecordingStub::Fault::Start;
    check("", 502, { { "error", "start_failed" } });
}

TEST_CASE("StartCoordinator：未配置或 core 拒绝提交时 begin 同步报错，不进入 pending")
{
    Harness harness;
    auto connection = connection_doc("127.0.0.1:5555");
    const auto check_rejected = [&](tasks::ConnectSubmitError expected) {
        std::lock_guard lock(harness.runtime_mutex);
        core::AsyncCallId call_id = 42;
        CHECK(harness.coordinator->begin(enabled_queue(), { }, call_id) == expected);
        CHECK(call_id == core::kInvalidAsyncCallId);
        CHECK_FALSE(harness.coordinator->pending());
        CHECK(harness.stub->appended_types().empty());
    };
    SUBCASE("未配置连接")
    {
        check_rejected(tasks::ConnectSubmitError::NotConfigured);
    }
    SUBCASE("触控模式被拒绝")
    {
        connection["touch_mode"] = "invalid";
        harness.set_connection(connection);
        check_rejected(tasks::ConnectSubmitError::InvalidTouchMode);
    }
    SUBCASE("非空 extras 被拒绝")
    {
        connection["extras"] = { { "control_unit", "MaaLinuxControlUnit" } };
        harness.stub->fault = RecordingStub::Fault::Extras;
        harness.set_connection(connection);
        check_rejected(tasks::ConnectSubmitError::InvalidExtras);
    }
    SUBCASE("异步连接提交失败")
    {
        harness.stub->fault = RecordingStub::Fault::Connect;
        harness.set_connection(connection);
        check_rejected(tasks::ConnectSubmitError::SubmitFailed);
    }
}

TEST_CASE("StartCoordinator：自动连接成功后按队列启动任务")
{
    for (int iteration = 0; iteration < 20; ++iteration) {
        CAPTURE(iteration);
        Harness harness(std::chrono::milliseconds(0));
        harness.coordinator->start();
        harness.set_connection(connection_doc("127.0.0.1:5555"));
        auto doc = harness.store.document();
        doc["game"] = { { "client_type", "YoStarEN" } };
        REQUIRE(tasks::ConfigUpdate(doc).apply(harness.store).ok);

        core::AsyncCallId call_id = 0;
        {
            // 与 HTTP 处理器一致持有 runtime_mutex，worker 不会在检查瞬时状态前启动任务。
            std::lock_guard lock(harness.runtime_mutex);
            REQUIRE(harness.coordinator->begin(enabled_queue(), tasks::StartSelection { }, call_id)
                == tasks::ConnectSubmitError::None);
            CHECK(call_id > 0);
            CHECK(harness.coordinator->pending());
        }

        CHECK(eventually_true([&] { return !harness.coordinator->pending(); }));
        CHECK(harness.stub->connected());
        const auto appended = harness.stub->appended_types();
        REQUIRE(appended.size() == 2);
        CHECK(appended[0] == "StartUp");
        CHECK(appended[1] == "Award");
        const auto params = harness.stub->params_snapshot();
        REQUIRE(params.size() == 2);
        CHECK(params[0].at("client_type") == "YoStarEN");
        CHECK_FALSE(params[1].contains("client_type"));
        CHECK(harness.log.by_type("start_failed").empty());

        CHECK(eventually_true([&] { return !harness.stub->running(); }));
    }
}

TEST_CASE("StartCoordinator：连接失败上报 start_failed(connect) 且不启动任务")
{
    Harness harness;
    harness.coordinator->start();
    harness.set_connection(connection_doc(std::string(core::kStubFailAddress)));

    core::AsyncCallId call_id = 0;
    REQUIRE(harness.coordinator->begin(enabled_queue(), tasks::StartSelection { }, call_id)
        == tasks::ConnectSubmitError::None);
    REQUIRE(eventually_true([&] {
        return !harness.coordinator->pending() && !harness.log.by_type("start_failed").empty();
    }));
    CHECK_FALSE(harness.stub->connected());
    CHECK(harness.stub->appended_types().empty());
    CHECK_FALSE(harness.stub->running());

    const auto failures = harness.log.by_type("start_failed");
    REQUIRE(failures.size() == 1);
    CHECK(failures[0].at("phase") == "connect");
    CHECK(failures[0].at("code") == "connect_failed");
    CHECK_FALSE(failures[0].value("why", std::string { }).empty());
}

TEST_CASE("StartCoordinator：连接成功后队列启动失败，广播 start_failed(start) 并清理本轮状态")
{
    using Fault = RecordingStub::Fault;
    using Kind = tasks::StartSelectionKind;
    auto queue = enabled_queue();
    const nlohmann::json disabled = {
        { "type", "Fight" }, { "enabled", false }, { "params", nlohmann::json::object() }
    };
    queue.insert(queue.begin() + 1, disabled);
    queue.push_back(disabled);
    const struct {
        Fault fault;
        tasks::StartSelection selection;
        std::string code;
        nlohmann::json params;
    } cases[] = {
        { Fault::Running, { }, "task_running", nullptr },
        { Fault::Disconnected, { }, "not_connected", nullptr },
        { Fault::None, { Kind::FromHere, 3 }, "no_enabled_tasks", nullptr },
        { Fault::None, { Kind::Once, 5 }, "task_not_found", { { "index", 5 } } },
        { Fault::AppendAward, { }, "task_append_failed", { { "index", 2 }, { "type", "Award" } } },
        { Fault::Start, { }, "start_failed", nullptr },
    };
    for (const auto& [fault, selection, code, params] : cases) {
        CAPTURE(code);
        Harness harness(std::chrono::milliseconds(0));
        harness.set_connection(connection_doc("127.0.0.1:5555"));
        harness.stub->fault = fault;
        harness.coordinator->start();
        {
            std::lock_guard lock(harness.runtime_mutex);
            core::AsyncCallId call_id = 0;
            REQUIRE(harness.coordinator->begin(queue, selection, call_id)
                == tasks::ConnectSubmitError::None);
            REQUIRE(call_id > 0);
            REQUIRE(harness.coordinator->pending());
        }
        REQUIRE(eventually_true([&] { return !harness.coordinator->pending(); }));
        harness.event_bus->request_stop_and_drain();
        const auto failures = harness.log.by_type("start_failed");
        REQUIRE(failures.size() == 1);
        CHECK(failures[0].at("phase") == "start");
        CHECK(failures[0].at("code") == code);
        if (params.is_null()) {
            CHECK_FALSE(failures[0].contains("params"));
        } else {
            CHECK(failures[0].at("params") == params);
        }
        CHECK_FALSE(failures[0].contains("why"));
        CHECK(harness.tracker.active_tasks().empty());
        if (fault == Fault::AppendAward || fault == Fault::Start) {
            CHECK(harness.stub->connected());
            CHECK_FALSE(harness.stub->running());
            CHECK_FALSE(harness.stub->CoreStub::start()); // 绕过注错，确认无残余任务
        }
    }
}

TEST_CASE("StartCoordinator：worker 启动前收到的连接失败不会被后续无关连接挤掉")
{
    Harness harness(std::chrono::milliseconds(0));
    harness.set_connection(connection_doc(std::string(core::kStubFailAddress)));
    core::AsyncCallId call_id = 0;
    constexpr int unrelated = 12;
    {
        std::lock_guard lock(harness.runtime_mutex);
        REQUIRE(harness.coordinator->begin(enabled_queue(), { }, call_id)
            == tasks::ConnectSubmitError::None);
        for (int i = 0; i < unrelated; ++i) {
            REQUIRE(harness.adapter->async_connect({ "adb", "127.0.0.1:5555" }) > 0);
        }
    }
    REQUIRE(eventually_true([&] { return harness.log.by_type("async_call").size() == 1 + unrelated; }));
    harness.coordinator->start();
    REQUIRE(eventually_true([&] { return !harness.coordinator->pending(); }));
    REQUIRE(eventually_true([&] { return !harness.log.by_type("start_failed").empty(); }));
    CHECK(harness.log.by_type("start_failed").front().at("phase") == "connect");
    CHECK(harness.stub->appended_types().empty());
}

TEST_CASE("StartCoordinator：取消自动启动后，即使连接成功也不执行队列")
{
    using namespace std::chrono_literals;
    std::promise<bool> handled;
    Harness harness(0ms, /*start_bus=*/false);
    harness.coordinator->start();
    harness.set_connection(connection_doc("127.0.0.1:5555"));

    {
        // 与 HTTP 处理器一样持有 runtime_mutex，直到取消完成，阻止 worker 提前启动。
        std::lock_guard lock(harness.runtime_mutex);
        core::AsyncCallId call_id = 0;
        REQUIRE(harness.coordinator->begin(enabled_queue(), { }, call_id)
            == tasks::ConnectSubmitError::None);
        REQUIRE(harness.coordinator->pending());

        // 广播先于监听者。排在 on_event 之后，确认协调器已处理本次连接结果。
        harness.event_bus->add_listener([call_id, &handled](const auto& type, const auto& payload) {
            if (type == "async_call" && payload.at("what") == "Connect"
                && payload.at("async_call_id") == call_id) {
                handled.set_value(payload.at("details").at("ret") == true);
            }
        });
        const auto deliver_result = [&] {
            auto result = handled.get_future();
            harness.event_bus->start();
            REQUIRE(result.wait_for(5s) == std::future_status::ready);
            REQUIRE(result.get());
        };
        SUBCASE("先取消，随后收到成功回调")
        {
            REQUIRE(harness.coordinator->cancel_pending());
            deliver_result();
        }
        SUBCASE("先收到成功回调，worker 取得运行锁前取消")
        {
            deliver_result();
            REQUIRE(harness.coordinator->cancel_pending());
        }
        CHECK_FALSE(harness.coordinator->pending());
        CHECK_FALSE(harness.coordinator->cancel_pending());
    }

    harness.coordinator->stop();
    harness.event_bus->request_stop_and_drain();
    CHECK(harness.stub->connected());
    CHECK(harness.stub->appended_types().empty());
    CHECK_FALSE(harness.stub->running());
    CHECK(harness.log.by_type("start_failed").empty());
}

TEST_CASE("Copilot API：原始作业上传、类型选择、临时任务与自动连接共用启动流程")
{
    using Json = nlohmann::json;
    using Fault = RecordingStub::Fault;
    Harness h(std::chrono::milliseconds(50));
    http::HttpServerConfig api;
    const auto ctx = h.context();
    http::bind_control_api(api, ctx);
    http::bind_copilot_api(api, ctx);
    auto doc = h.store.document();
    doc["task_queue"] = enabled_queue();
    REQUIRE(tasks::ConfigUpdate(doc).apply(h.store).ok);
    const Json upload = {
        { "filename", "测试.json" },
        { "content", R"({"stage_name":"main_01-07","actions":[]})" },
    };
    const auto saved = api.upload_copilot(upload.dump());
    REQUIRE(saved.status == 201);
    const auto metadata = Json::parse(saved.body);
    REQUIRE(metadata.at("task_type") == "Copilot");
    CHECK(metadata.at("stage_name") == "main_01-07");
    const auto filename = metadata.at("filename").get<std::string>();
    const auto body = Json { { "filename", filename } }.dump();
    const auto start = [&] { return api.start_copilot(body); };
    const auto check_error = [](const http::ApiReply& reply, int status, const char* code) {
        CHECK(reply.status == status);
        CHECK(Json::parse(reply.body).at("error") == code);
    };

    SUBCASE("错误码与类型边界")
    {
        check_error(api.upload_copilot("["), 400, "invalid_json");
        check_error(api.upload_copilot("{}"), 400, "invalid_copilot_request");
        const auto invalid = api.upload_copilot(R"({"filename":"a.json","content":"{}"})");
        check_error(invalid, 400, "invalid_copilot_content");
        CHECK(Json::parse(invalid.body).at("params").at("field") == "/stage_name");
        check_error(api.start_copilot(R"({"filename":"../a.json"})"), 400, "invalid_copilot_filename");
        check_error(api.start_copilot(R"({"filename":"00000000000000000000000000000000.json"})"), 404, "copilot_not_found");
        check_error(api.start_copilot(Json { { "filename", filename }, { "params", { } } }.dump()),
            400, "invalid_copilot_request");
        for (const auto* type : { "SSSCopilot", "Fight", "" }) {
            check_error(api.start_copilot(Json { { "filename", filename }, { "task_type", type } }.dump()),
                400, "invalid_copilot_task_type");
        }
        check_error(start(), 409, "connection_not_configured");
        CHECK(h.stub->appended_types().empty());
    }
    SUBCASE("自动连接、互斥、同名上传不影响待启动文件或持久化队列")
    {
        h.set_connection(connection_doc("127.0.0.1:5555"));
        const auto before = h.store.document();
        const auto reply = start();
        REQUIRE(reply.status == 202);
        CHECK(Json::parse(reply.body).at("connecting") == true);
        CHECK(Json::parse(api.get_status().body).at("run_source") == "tool");
        check_error(start(), 409, "task_running");
        check_error(api.start_depot(), 409, "task_running");
        check_error(api.start(""), 409, "task_running");
        const auto other = api.upload_copilot(upload.dump());
        CHECK(Json::parse(other.body).at("filename") != filename);
        h.coordinator->start();
        REQUIRE(eventually_true([&] { return !h.log.by_type("completed").empty(); }));
        CHECK(h.log.by_type("completed").front().at("run_source") == "tool");
        const auto steps = h.log.by_type("subtask");
        REQUIRE(steps.size() == 3);
        CHECK(steps.front().at("kind") == "copilot_action");
        CHECK(h.stub->appended_types() == std::vector<std::string> { "Copilot" });
        const auto path = maaweb::webui::util::path_to_utf8(h.dir.path / "copilot" / filename);
        CHECK(h.stub->params_snapshot().at(0) == Json { { "filename", path } });
        CHECK(h.store.document() == before);
    }
    SUBCASE("自动连接可取消")
    {
        h.set_connection(connection_doc("127.0.0.1:5555"));
        REQUIRE(start().status == 202);
        CHECK(Json::parse(api.stop().body).at("cancelled") == true);
        CHECK_FALSE(h.coordinator->pending());
        CHECK(h.stub->appended_types().empty());
    }
    SUBCASE("自动连接失败带工具来源")
    {
        h.coordinator->start();
        h.set_connection(connection_doc(std::string(core::kStubFailAddress)));
        REQUIRE(start().status == 202);
        REQUIRE(eventually_true([&] { return !h.log.by_type("start_failed").empty(); }));
        const auto failed = h.log.by_type("start_failed").front();
        CHECK(failed.at("code") == "connect_failed");
        CHECK(failed.at("run_source") == "tool");
    }
    SUBCASE("已连接时追加或启动失败回滚，再次执行可覆盖为悖论并停止")
    {
        REQUIRE(h.stub->async_connect({ "adb", "127.0.0.1:5555" }) > 0);
        REQUIRE(eventually_true([&] { return h.stub->connected(); }));
        h.stub->fault = Fault::AppendCopilot;
        check_error(start(), 502, "task_append_failed");
        h.stub->fault = Fault::Start;
        check_error(start(), 502, "start_failed");
        CHECK_FALSE(h.stub->CoreStub::start());
        CHECK_FALSE(h.tracker.tool_run());
        h.stub->fault = Fault::None;
        const auto request = Json { { "filename", filename }, { "task_type", "ParadoxCopilot" } };
        REQUIRE(api.start_copilot(request.dump()).status == 202);
        REQUIRE(eventually_true([&] { return !h.log.by_type("task_chain").empty(); }));
        CHECK(h.stub->appended_types().back() == "ParadoxCopilot");
        const auto status = Json::parse(api.get_status().body);
        CHECK(status.at("run_source") == "tool");
        CHECK(status.at("active_tasks").empty());
        CHECK_FALSE(h.tracker.active_task_id(0));
        check_error(start(), 409, "task_running");
        REQUIRE(api.stop().status == 202);
        REQUIRE(eventually_true([&] { return h.log.by_type("task_chain").size() >= 2; }));
        CHECK(h.log.by_type("task_chain").back().at("action") == "stopped");
    }
}

TEST_CASE("日程预览与直接启动、自动连接启动共用评估，只有启动发布跳过事件")
{
    using Json = nlohmann::json;
    Harness h;
    h.set_connection(connection_doc("127.0.0.1:5555"));
    REQUIRE(h.store.apply_task_queue(Json::parse(R"([
        {"type":"Award","enabled":false},
        {"type":"Fight","gui":{"fight":{"use_weekly_schedule":true,"weekly_schedule":[2]}}},
        {"type":"Fight","params":{"stage":"1-7"},"gui":{"fight":{"inventory_target":{"id":"30013","count":5}}}},
        {"type":"Award"}
    ])"))
            .ok);
    const auto before = h.store.document();
    Json logs = Json::array();
    auto ctx = h.context();
    ctx.publish_skip = [&](const Json& payload) { logs.push_back(payload); };
    http::HttpServerConfig api;
    http::bind_control_api(api, ctx);
    const auto monday = h.now_ms();
    h.now_ms = [&] {
        const bool unlocked = std::async(std::launch::async, [&] {
            return std::unique_lock(h.runtime_mutex, std::try_to_lock).owns_lock();
        }).get();
        REQUIRE(unlocked);
        return monday;
    };

    SUBCASE("已连接，按库存差额下发")
    {
        maaweb::test::write_text(h.dir.path / "data/depot/stub/Official.json",
            R"({"synced_at":"2026-12-27T20:00:00Z","items":{"30013":2}})");
        REQUIRE(h.stub->async_connect({ "adb", "127.0.0.1:5555" }) > 0);
        REQUIRE(eventually_true([&] { return h.stub->connected(); }));
    }
    SUBCASE("自动连接，库存缺失保留 warning")
    {
        h.stub->fault = RecordingStub::Fault::PauseConnect;
    }
    SUBCASE("只预览，运行中仍可查看；全部跳过时启动保留 409")
    {
        h.stub->fault = RecordingStub::Fault::Running;
        const auto preview = api.get_schedule_preview("once", "2");
        REQUIRE(preview.status == 200);
        const auto result = Json::parse(preview.body);
        CHECK(result.at("all_skipped") == true);
        CHECK(result.at("entries").at(0).at("skip") == "fight_inventory_unavailable");
        CHECK(logs.empty());
        h.stub->fault = RecordingStub::Fault::None;
        const auto start = api.start(R"({"mode":"once","index":2})");
        CHECK(start.status == 409);
        CHECK(Json::parse(start.body).at("error") == "no_runnable_tasks");
        REQUIRE(logs.size() == 1);
        CHECK(logs.at(0).at("kind") == "fight_inventory_unavailable");
        CHECK_FALSE(h.coordinator->pending());
        CHECK(h.stub->appended_types().empty());
        return;
    }
    const bool connected = h.stub->connected();
    const auto preview = api.get_schedule_preview("all", "");
    REQUIRE(preview.status == 200);
    const auto result = Json::parse(preview.body);
    CHECK(result.at("all_skipped") == false);
    const auto& entries = result.at("entries");
    REQUIRE(entries.size() == 3);
    CHECK(entries.at(0).at("skip") == "fight_skipped_weekly_schedule");
    CHECK(entries.at(0).at("index") == 1);
    CHECK(entries.at(1).at("run") == connected);
    CHECK(entries.at(2).at("type") == "Award");
    CHECK(logs.empty());
    CHECK_FALSE(h.coordinator->pending());
    CHECK(h.stub->appended_types().empty());
    const auto start = api.start("");
    REQUIRE(start.status == 202);
    const auto accepted = Json::parse(start.body);
    CHECK(accepted.at("started") == connected);
    auto expected = Json::array();
    for (const auto& entry : entries) {
        expected.push_back({ { "index", entry.at("index") }, { "skip", entry.at("skip") },
            { "level", entry.at("level") } });
    }
    CHECK(accepted.at("decisions") == expected);
    if (connected) {
        CHECK(accepted.at("skipped_indices") == Json::array({ 1 }));
        CHECK(entries.at(1).at("overrides").at("drops") == Json { { "30013", 3 } });
        CHECK(h.stub->params_snapshot().at(0).at("drops") == entries.at(1).at("overrides").at("drops"));
    } else {
        CHECK(accepted.at("connecting") == true);
        CHECK(accepted.at("skipped_indices") == Json::array({ 1, 2 }));
        CHECK(entries.at(1).at("level") == "warning");
        CHECK(api.get_schedule_preview("all", "").body == preview.body);
        CHECK(h.coordinator->pending());
    }
    CHECK(logs.size() == accepted.at("skipped_indices").size());
    CHECK(h.store.document() == before);
}

TEST_CASE("Fight：直接与自动连接启动遵守选区、周计划、一次性碎石和原下标")
{
    using Json = nlohmann::json;
    Harness h;
    h.set_connection(connection_doc("127.0.0.1:5555"));
    http::HttpServerConfig api;
    Json logs = Json::array();
    auto ctx = h.context();
    ctx.publish_skip = [&](const Json& payload) { logs.push_back(payload); };
    http::bind_control_api(api, ctx);
    auto doc = h.store.document();
    doc["task_queue"] = Json::parse(R"([
        {"type":"Fight","enabled":true,"params":{},"gui":{"fight":{"use_weekly_schedule":true,"weekly_schedule":[]}}},
        {"type":"Fight","enabled":true,"params":{"stage":"1-7","medicine":5}}])");
    REQUIRE(tasks::ConfigUpdate(doc).apply(h.store).ok);
    const Json once = { { "index", 1 }, { "count", 2 }, { "entry", doc.at("task_queue").at(1) } };
    Json body = { { "fight_stone_once", Json::array({ once }) } };
    SUBCASE("无可执行任务在连接前跳过")
    {
        const auto reply = api.start(R"({"mode":"once","index":0})");
        CHECK(reply.status == 409);
        CHECK(Json::parse(reply.body).at("error") == "no_runnable_tasks");
        CHECK_FALSE(h.coordinator->pending());
        REQUIRE(logs.size() == 1);
        CHECK(logs[0].at("kind") == "fight_skipped_weekly_schedule");
        CHECK(logs[0].at("ts") == h.now_ms());
        return;
    }
    SUBCASE("快照不一致、重复、越界与选区外不允许临时启用")
    {
        auto bad = body;
        bad["fight_stone_once"][0]["entry"]["params"]["stage"] = "1-8";
        CHECK(api.start(bad.dump()).status == 400);
        bad = body;
        bad["fight_stone_once"].push_back(once);
        CHECK(api.start(bad.dump()).status == 400);
        bad = body;
        bad["fight_stone_once"][0]["count"] = 1000;
        CHECK(api.start(bad.dump()).status == 400);
        body["mode"] = "once";
        body["index"] = 0;
        CHECK(api.start(body.dump()).status == 400);
        CHECK_FALSE(h.coordinator->pending());
        return;
    }
    SUBCASE("已连接，从此处运行")
    {
        REQUIRE(h.stub->async_connect({ "adb", "127.0.0.1:5555" }) > 0);
        REQUIRE(eventually_true([&] { return h.stub->connected(); }));
        body["mode"] = "from_here";
        body["index"] = 0;
    }
    SUBCASE("自动连接，全队运行") { h.coordinator->start(); }
    const auto reply = api.start(body.dump());
    REQUIRE(reply.status == 202);
    CHECK(Json::parse(reply.body).at("skipped_indices") == Json::array({ 0 }));
    REQUIRE(eventually_true([&] { return !h.log.by_type("completed").empty(); }));
    const auto params = h.stub->params_snapshot();
    REQUIRE(params.size() == 1);
    CHECK(params[0].at("medicine") == 999);
    CHECK(params[0].at("stone") == 2);
    CHECK_FALSE(params[0].contains("gui"));
    CHECK(h.log.by_type("task_chain").front().at("index") == 1);
    CHECK(h.store.document().at("task_queue") == doc.at("task_queue"));
}

TEST_CASE("Recruit：一次性加急许可按选区注入、校验快照且不落盘，自动连接沿用")
{
    using Json = nlohmann::json;
    const auto legacy_queue = Json::parse(R"([
        {"type":"Recruit","enabled":true,"params":{"select":[4],"confirm":[3,4],"expedite":true}},
        {"type":"Award","enabled":true,"params":{}},
        {"type":"Recruit","enabled":true,"params":{"select":[4],"confirm":[4]}}
    ])");
    Harness h(std::chrono::milliseconds(30), true, legacy_queue);
    http::HttpServerConfig api;
    const auto ctx = h.context();
    http::bind_control_api(api, ctx);
    http::bind_tasks_api(api, ctx);
    const auto before = h.store.document();
    const auto listed = Json::parse(api.get_tasks().body).at("queue");
    REQUIRE(listed.size() == 3);
    CHECK_FALSE(listed.at(0).at("params").contains("expedite"));
    const Json armed = { { "index", 2 }, { "entry", listed.at(2) } };
    Json body = { { "mode", "from_here" }, { "index", 1 },
        { "recruit_expedite_once", Json::array({ armed }) } };
    SUBCASE("快照不一致、重复、越界、选区外与非 Recruit 拒绝")
    {
        auto bad = body;
        bad["recruit_expedite_once"][0]["entry"]["params"]["expedite"] = true;
        CHECK(api.start(bad.dump()).status == 400);
        bad = body;
        bad["recruit_expedite_once"].push_back(armed);
        CHECK(api.start(bad.dump()).status == 400);
        bad = body;
        bad["recruit_expedite_once"][0]["index"] = 3;
        CHECK(api.start(bad.dump()).status == 400);
        bad = body;
        bad["mode"] = "once";
        bad["index"] = 0;
        CHECK(api.start(bad.dump()).status == 400);
        bad = body;
        bad["recruit_expedite_once"][0] = { { "index", 1 }, { "entry", listed.at(1) } };
        CHECK(api.start(bad.dump()).status == 400);
        bad = body;
        bad["recruit_expedite_once"] = Json::object();
        CHECK(api.start(bad.dump()).status == 400);
        CHECK_FALSE(h.coordinator->pending());
        CHECK(h.stub->appended_types().empty());
        return;
    }
    SUBCASE("已连接，从此处运行")
    {
        REQUIRE(h.stub->async_connect({ "adb", "127.0.0.1:5555" }) > 0);
        REQUIRE(eventually_true([&] { return h.stub->connected(); }));
    }
    SUBCASE("自动连接，全选")
    {
        h.coordinator->start();
        body = { { "mode", "all" }, { "recruit_expedite_once", Json::array({ armed }) } };
    }
    const auto reply = api.start(body.dump());
    REQUIRE(reply.status == 202);
    CHECK(eventually_true([&] {
        const auto status = Json::parse(api.get_status().body);
        for (const auto& task : status.at("active_tasks")) {
            if (task.at("index") == 2)
                return task.value("expedite_once", false);
        }
        return false;
    }));
    REQUIRE(eventually_true([&] { return !h.log.by_type("completed").empty(); }));
    const auto types = h.stub->appended_types();
    const auto params = h.stub->params_snapshot();
    if (body.at("mode") == "all") {
        CHECK(types == std::vector<std::string> { "Recruit", "Award", "Recruit" });
        REQUIRE(params.size() == 3);
        CHECK_FALSE(params[0].contains("expedite"));
        CHECK_FALSE(params[1].contains("expedite"));
        CHECK(params[2].at("expedite") == true);
        CHECK(params[2].at("server") == "CN");
    } else {
        CHECK(types == std::vector<std::string> { "Award", "Recruit" });
        REQUIRE(params.size() == 2);
        CHECK_FALSE(params[0].contains("expedite"));
        CHECK(params[1].at("expedite") == true);
        CHECK(params[1].at("server") == "CN");
    }
    CHECK(h.store.document() == before);
    CHECK_FALSE(h.log.by_type("completed").empty());
}

TEST_CASE("PUT /api/config：空闲时能修复损坏的旧队列，响应和落盘共用规范化结果")
{
    using Json = nlohmann::json;
    Harness h(std::chrono::milliseconds(20), true, Json::object());
    const auto file = h.dir.path / "maaweb.json";
    const auto before = h.store.document();
    REQUIRE(before.at("task_queue").is_object());
    const auto probe = cfg::read_config_readonly(file);
    REQUIRE(probe.ok);
    CHECK(probe.doc == before);
    CHECK_FALSE(h.store.snapshot_for_update(false).contains("task_queue"));

    http::HttpServerConfig api;
    int resolutions = 0;
    h.infrast_resolver = [&](std::string_view name, std::string&) {
        ++resolutions;
        CHECK(name == "/old/plan.json");
        return tasks::InfrastPlanTarget { "builtin/plan.json", "/old/plan.json", 1 };
    };
    http::bind_config_api(api, h.context(), { });

    auto request = before;
    request["future"] = { { "key", 7 } };
    request["task_queue"] = Json::parse(R"([
        {"type":"Infrast","params":{"mode":10000,"facility":["Mfg"],"filename":"/old/plan.json"}},
        {"type":"Fight","name":"  LS  ","params":{"stage":"LS-6","server":"US","future":3}}
    ])");
    auto expected = request;
    expected["task_queue"] = Json::parse(R"([
        {"type":"Infrast","enabled":true,"params":{"mode":10000,"facility":["Mfg"],"filename":"builtin/plan.json"}},
        {"type":"Fight","enabled":true,"name":"LS","params":{"stage":"LS","future":3}}
    ])");
    const auto saved = api.put_config(request.dump());
    REQUIRE(saved.status == 200);
    CHECK(resolutions == 1);
    CHECK(Json::parse(saved.body).at("config") == expected);
    CHECK(h.store.document() == expected);
    CHECK(Json::parse(maaweb::test::read_text(file)) == expected);
    CHECK(Json::parse(maaweb::test::read_text(h.dir.path / "maaweb.json.bak")) == before);
}

TEST_CASE("配置保存：自动连接期间按规范化队列判断改动")
{
    using Json = nlohmann::json;
    const auto legacy_queue = Json::parse(R"([{"type":"Award"},{"type":"StartUp"}])");
    Harness h(std::chrono::milliseconds(20), true, legacy_queue);
    http::HttpServerConfig api;
    http::bind_config_api(api, h.context(), { });
    h.stub->fault = RecordingStub::Fault::PauseConnect;
    REQUIRE(h.store.document().at("task_queue") == legacy_queue);
    const auto validated = tasks::validate_task_queue(legacy_queue);
    REQUIRE(validated.ok);
    {
        std::lock_guard lock(h.runtime_mutex);
        core::AsyncCallId call_id = 0;
        REQUIRE(h.coordinator->begin(validated.normalized, tasks::StartSelection { }, call_id)
            == tasks::ConnectSubmitError::None);
    }
    REQUIRE(h.coordinator->pending());

    // 等待连接时，请求只改顶层 GUI，原样回传缺省字段仍等价。
    auto request = h.store.document();
    request["gui"] = { { "layout", "compact" } };
    auto reply = api.put_config(request.dump());
    REQUIRE(reply.status == 200);

    CHECK(h.store.document().at("task_queue") == validated.normalized);

    // 显式默认值与当前规范化结果等价。
    request = h.store.document();
    request["task_queue"] = Json::parse(R"([
        {"type":"Award","enabled":true,"params":{}},
        {"type":"StartUp","enabled":true,"params":{}}
    ])");
    reply = api.put_config(request.dump());
    REQUIRE(reply.status == 200);

    const auto saved = h.store.document();
    const auto rejected = [&](const Json& incoming, int status, const char* error) {
        const auto result = api.put_config(incoming.dump());
        CHECK(result.status == status);
        CHECK(Json::parse(result.body).at("error") == error);
        CHECK(h.store.document() == saved);
    };
    request = saved;
    request.erase("task_queue");
    rejected(request, 409, "task_running");

    request = saved;
    request["task_queue"][0]["params"]["award"] = false;
    rejected(request, 409, "task_running");

    request = saved;
    request["task_queue"][0]["name"] = "renamed";
    rejected(request, 409, "task_running");

    request = saved;
    std::swap(request["task_queue"][0], request["task_queue"][1]);
    rejected(request, 409, "task_running");

    request = saved;
    request["game"]["client_type"] = "YoStarEN";
    rejected(request, 409, "client_type_locked");

    request = saved;
    request["task_queue"][0]["enabled"] = "yes";
    rejected(request, 400, "invalid_task_entry");
}

TEST_CASE("识别工具：自动连接期间保留身份、互斥，固定公招参数，队列草稿不参与执行")
{
    using Json = nlohmann::json;
    Harness h;
    http::HttpServerConfig api;
    const auto ctx = h.context();
    http::bind_control_api(api, ctx);
    http::bind_recognition_api(api, ctx);
    h.set_connection(connection_doc("127.0.0.1:5555"));
    const auto before = h.store.document();
    const auto status = [&] { return Json::parse(api.get_status().body); };
    CHECK(Json::parse(api.get_operbox().body).at("available") == false);
    CHECK(Json::parse(api.get_recruit().body).at("available") == false);
    CHECK(status().at("tool_type").is_null());

    SUBCASE("计算不选标签、不调时间、不招募")
    {
        REQUIRE(api.start_recruit().status == 202);
        CHECK(status().at("tool_type") == "Recruit");
        CHECK(api.start_operbox().status == 409);
        CHECK(api.start_depot().status == 409);
        CHECK(api.start("").status == 409);
        h.coordinator->start();
        REQUIRE(eventually_true([&] { return !h.log.by_type("completed").empty(); }));
        CHECK(h.stub->params_snapshot().at(0) == Json::parse(R"({
            "times":0,"select":[],"confirm":[-1],"set_time":false,
            "refresh":false,"expedite":false,"server":"CN"
        })"));
        const auto steps = h.log.by_type("subtask");
        REQUIRE(steps.size() == 2);
        CHECK(steps.front().at("kind") == "recruit_tags_detected");
        CHECK(steps.back().at("params").at("result").size() == 2);
        CHECK(status().at("tool_type").is_null());
        REQUIRE(api.start_operbox().status == 202);
        CHECK(status().at("tool_type") == "OperBox");
        CHECK(h.stub->params_snapshot().back() == Json::object());
        CHECK_FALSE(h.tracker.active_task_id(0));
        CHECK(api.stop().status == 202);
    }
    SUBCASE("取消自动连接")
    {
        REQUIRE(api.start_operbox().status == 202);
        CHECK(status().at("tool_type") == "OperBox");
        CHECK(Json::parse(api.stop().body).at("cancelled") == true);
        CHECK(status().at("tool_type").is_null());
        CHECK(h.stub->appended_types().empty());
    }
    SUBCASE("异步启动失败回滚")
    {
        h.stub->fault = RecordingStub::Fault::Start;
        h.coordinator->start();
        REQUIRE(api.start_operbox().status == 202);
        REQUIRE(eventually_true([&] { return !h.log.by_type("start_failed").empty(); }));
        CHECK(h.log.by_type("start_failed").front().at("tool_type") == "OperBox");
        CHECK(status().at("tool_type").is_null());
        CHECK_FALSE(h.stub->CoreStub::start());
    }
    CHECK(h.store.document() == before);
}

TEST_CASE("Infrast：整队、单次和从此处均按周排班跳过，预览静默且不解析跳过项的方案")
{
    using Json = nlohmann::json;
    Harness h;
    h.set_connection(connection_doc("127.0.0.1:5555"));
    // 模拟已保存的文件后来被移走。无 Fight 时不应加载关卡目录。
    h.now_ms = [] {
        FAIL("基建周排班不需要关卡快照");
        return 0LL;
    };
    auto queue = Json::parse(R"([
        {"type":"Award"},
        {"type":"Infrast","params":{"mode":10000,"facility":["Mfg"],"filename":"builtin/missing.json"},
         "gui":{"infrast":{"use_weekly_schedule":true,"weekly_schedule":[]}}},
        {"type":"Infrast","params":{"facility":["Mfg"]},"gui":{"infrast":{"use_weekly_schedule":true}}}
    ])");
    auto logs = Json::array();
    auto ctx = h.context();
    ctx.publish_skip = [&](const Json& payload) { logs.push_back(payload); };
    http::HttpServerConfig api;
    http::bind_control_api(api, ctx);
    std::string mode = "all";
    SUBCASE("整队自动连接") { h.coordinator->start(); }
    SUBCASE("已连接，从此处运行")
    {
        mode = "from_here";
        REQUIRE(h.stub->async_connect({ "adb", "127.0.0.1:5555" }) > 0);
        REQUIRE(eventually_true([&] { return h.stub->connected(); }));
    }
    SUBCASE("单次运行忽略禁用状态，仍遵守排班，全部跳过不发起连接")
    {
        mode = "once";
        queue[1]["enabled"] = false;
    }
    REQUIRE(h.store.apply_task_queue(queue).ok);
    const auto before = h.store.document();
    const auto preview = api.get_schedule_preview(mode, mode == "all" ? "" : "1");
    REQUIRE(preview.status == 200);
    const auto result = Json::parse(preview.body);
    CHECK(result.at("all_skipped") == (mode == "once"));
    const auto& entries = result.at("entries");
    const auto position = mode == "all" ? 1 : 0;
    const auto& skipped = entries.at(position);
    CHECK(skipped.at("index") == 1);
    CHECK(skipped.at("run") == false);
    CHECK(skipped.at("skip") == "infrast_skipped_weekly_schedule");
    CHECK(skipped.at("level") == "info");
    CHECK(skipped.at("next_due_at").is_null());
    CHECK(logs.empty());

    const auto start = api.start(mode == "all" ? "" : Json { { "mode", mode }, { "index", 1 } }.dump());
    REQUIRE(logs.size() == 1);
    CHECK(logs[0].at("task_chain") == "Infrast");
    CHECK(logs[0].at("task_id") == 0);
    CHECK(logs[0].at("kind") == skipped.at("skip"));
    CHECK(logs[0].at("level") == skipped.at("level"));
    CHECK(logs[0].at("params") == Json { { "index", 1 } });
    CHECK(h.store.document() == before);
    const auto body = Json::parse(start.body);
    if (mode == "once") {
        CHECK(start.status == 409);
        CHECK(body.at("error") == "no_runnable_tasks");
        CHECK_FALSE(h.coordinator->pending());
        CHECK(h.stub->appended_types().empty());
        return;
    }
    REQUIRE(start.status == 202);
    CHECK(body.at("started") == (mode == "from_here"));
    CHECK(body.at("skipped_indices") == Json::array({ 1 }));
    CHECK(body.at("decisions").at(position).at("skip") == skipped.at("skip"));
    CHECK(entries.back().at("next_due_at") == result.at("yj").at("next_day_at"));
    REQUIRE(eventually_true([&] { return !h.log.by_type("completed").empty(); }));
    const auto expected = mode == "all" ? std::vector<std::string> { "Award", "Infrast" }
                                        : std::vector<std::string> { "Infrast" };
    CHECK(h.stub->appended_types() == expected);
    CHECK(h.log.by_type("task_chain").back().at("index") == 2);
}

TEST_CASE("Infrast：写入规范化、启动预检、绝对路径下发与运行中改参")
{
    using Json = nlohmann::json;
    Harness h(std::chrono::milliseconds(50));
    maaweb::webui::resources::InfrastPlanStore plans(h.dir.path / "resource", h.dir.path / "data");
    h.infrast_resolver = [&plans](std::string_view filename, std::string& code)
        -> std::optional<tasks::InfrastPlanTarget> {
        auto resolved = plans.resolve(filename);
        if (!resolved.ok()) {
            code = resolved.error;
            return std::nullopt;
        }
        return std::move(resolved.target);
    };
    const auto builtin_file
        = h.dir.path / "resource" / "custom_infrast" / "153_layout_3_times_a_day.json";
    maaweb::test::write_text(builtin_file,
        R"({"title":"153","plans":[{"name":"A","rooms":{}},{"name":"B","rooms":{}}]})");
    const auto absolute = maaweb::webui::util::path_to_utf8(builtin_file);

    http::HttpServerConfig api;
    auto logs = Json::array();
    auto ctx = h.context();
    ctx.publish_skip = [&](const Json& payload) { logs.push_back(payload); };
    http::bind_tasks_api(api, ctx);
    http::bind_control_api(api, ctx);
    http::bind_config_api(api, ctx, { });

    const auto entry = [](const Json& filename, int plan_index) {
        return Json { { "type", "Infrast" },
            { "enabled", true },
            { "params", { { "mode", tasks::kInfrastModeCustom }, { "facility", { "Mfg" } }, { "filename", filename }, { "plan_index", plan_index } } } };
    };
    const auto put = [&](const Json& item) {
        return api.put_tasks(Json { { "queue", Json::array({ item }) } }.dump());
    };
    const auto entry_error = [](const http::ApiReply& reply, const char* field, const char* reason) {
        CHECK(reply.status == 400);
        const Json body = Json::parse(reply.body);
        CHECK(body.at("error") == "invalid_task_entry");
        CHECK(body.at("params").at("index") == 0);
        CHECK(body.at("params").at("field") == field);
        CHECK(body.at("params").at("reason") == reason);
    };

    SUBCASE("写入：逻辑 ID 与受控目录内旧绝对路径都规范化为逻辑 ID")
    {
        const auto saved = put(entry("builtin/153_layout_3_times_a_day.json", 1));
        REQUIRE(saved.status == 200);
        CHECK(Json::parse(saved.body).at("queue").at(0).at("params").at("filename")
            == "builtin/153_layout_3_times_a_day.json");
        CHECK(h.store.document().at("task_queue").at(0).at("params").at("filename")
            == "builtin/153_layout_3_times_a_day.json");
        CHECK(Json::parse(maaweb::test::read_text(h.dir.path / "maaweb.json"))
                  .at("task_queue")
                  .at(0)
                  .at("params")
                  .at("filename")
            == "builtin/153_layout_3_times_a_day.json");

        const auto migrated = put(entry(absolute, 0));
        REQUIRE(migrated.status == 200);
        CHECK(Json::parse(migrated.body).at("queue").at(0).at("params").at("filename")
            == "builtin/153_layout_3_times_a_day.json");
        CHECK(h.store.document().at("task_queue").at(0).at("params").at("plan_index") == 0);
    }
    SUBCASE("写入：越权路径、缺失文件、缺 filename 与越界 plan_index 拒绝落盘")
    {
        const auto before = h.store.document();
        entry_error(put(entry("/etc/passwd", 0)), "params.filename", "infrast_plan_out_of_scope");
        entry_error(put(entry("builtin/missing.json", 0)), "params.filename",
            "infrast_plan_not_found");
        entry_error(put(entry("builtin/153_layout_3_times_a_day.json", 2)), "params.plan_index",
            "infrast_plan_index_out_of_range");
        entry_error(put(Json { { "type", "Infrast" },
                        { "params", { { "mode", tasks::kInfrastModeCustom }, { "facility", { "Mfg" } } } } }),
            "params.filename", "missing_field");
        CHECK(h.store.document() == before);
    }
    SUBCASE("单项改参与整份配置写入口同样校验")
    {
        REQUIRE(put(entry("builtin/153_layout_3_times_a_day.json", 0)).status == 200);
        const auto before = h.store.document();
        entry_error(api.put_task_params(
                        0, Json { { "params", entry("/etc/passwd", 0).at("params") } }.dump()),
            "params.filename", "infrast_plan_out_of_scope");
        auto doc = before;
        REQUIRE(h.stub->async_connect({ "adb", "127.0.0.1:5555" }) > 0);
        REQUIRE(eventually_true([&] { return h.stub->connected(); }));
        doc["game"]["client_type"] = "YoStarEN";
        doc["task_queue"] = Json::array({ entry("builtin/153_layout_3_times_a_day.json", 7) });
        // 后续条目的结构错误优先于前面条目的方案错误，两者都不能触发切换客户端。
        doc["task_queue"].push_back({ { "type", "Award" }, { "params", false } });
        const auto invalid = api.put_config(doc.dump());
        CHECK(invalid.status == 400);
        CHECK(Json::parse(invalid.body).at("params") == Json { { "index", 1 }, { "field", "params" }, { "reason", "invalid_params_type" } });
        doc["task_queue"].erase(1);
        entry_error(api.put_config(doc.dump()), "params.plan_index",
            "infrast_plan_index_out_of_range");
        CHECK(h.stub->connected());
        CHECK(h.store.document() == before);
    }
    SUBCASE("自动时段：三种写入口保留过期下标，预览和自动连接仅覆盖下发值")
    {
        h.set_connection(connection_doc("127.0.0.1:5555"));
        maaweb::test::write_text(builtin_file,
            R"({"plans":[{},{"name":"全天班","period":[["0:00","23:59"]]}]})");
        auto item = entry(absolute, 99);
        item["gui"]["infrast"]["plan_auto"] = true;
        REQUIRE(put(item).status == 200);
        REQUIRE(api.put_task_params(0, Json { { "params", item.at("params") } }.dump()).status == 200);
        REQUIRE(api.put_config(h.store.document().dump()).status == 200);
        const auto before = h.store.document();
        CHECK(before.at("task_queue")[0].at("params").at("plan_index") == 99);
        const auto preview = api.get_schedule_preview("once", "0");
        REQUIRE(preview.status == 200);
        const auto result = Json::parse(preview.body);
        const auto& pick = result.at("entries").at(0);
        CHECK(pick.at("run") == true);
        CHECK(pick.at("overrides") == Json { { "plan_index", 1 } });
        CHECK(pick.at("note") == "全天班 · 00:00–23:59");
        CHECK(pick.at("next_change_at") > result.at("now"));
        CHECK(h.stub->appended_types().empty());
        CHECK(h.store.document() == before);
        h.coordinator->start();
        const auto reply = api.start(R"({"mode":"once","index":0})");
        REQUIRE(reply.status == 202);
        CHECK(Json::parse(reply.body).at("connecting") == true);
        REQUIRE(eventually_true([&] { return !h.stub->appended_types().empty(); }));
        const auto params = h.stub->params_snapshot();
        CHECK(params.at(0).at("filename") == absolute);
        CHECK(params.at(0).at("plan_index") == pick.at("overrides").at("plan_index"));
        CHECK(logs.empty());
        CHECK(h.store.document() == before);
    }
    SUBCASE("自定义模式写成 10000.0 时仍校验文件，按时段预览并下发整数枚举")
    {
        auto item = entry("builtin/missing.json", 0);
        item["params"]["mode"] = 10000.0;
        item["gui"]["infrast"]["plan_auto"] = true;
        entry_error(put(item), "params.filename", "infrast_plan_not_found");
        maaweb::test::write_text(builtin_file,
            R"({"plans":[{},{"name":"B","period":[["00:00","23:59"]]}]})");
        item["params"]["filename"] = absolute;
        REQUIRE(put(item).status == 200);
        const auto before = h.store.document();
        CHECK(before.at("task_queue")[0].at("params").at("filename")
            == "builtin/153_layout_3_times_a_day.json");
        const auto preview = api.get_schedule_preview("all", "");
        REQUIRE(preview.status == 200);
        CHECK(Json::parse(preview.body).at("entries")[0].at("overrides").at("plan_index") == 1);
        REQUIRE(h.stub->async_connect({ "adb", "127.0.0.1:5555" }) > 0);
        REQUIRE(eventually_true([&] { return h.stub->connected(); }));
        REQUIRE(api.start("").status == 202);
        const auto sent = h.stub->params_snapshot().at(0);
        CHECK(sent.at("mode").is_number_integer());
        CHECK(sent.at("filename") == absolute);
        CHECK(sent.at("plan_index") == 1);
        CHECK(h.store.document() == before);
    }
    SUBCASE("自动时段：未设置任何时段时预览静默，启动告警并执行首项")
    {
        auto item = entry(absolute, 1);
        item["gui"]["infrast"]["plan_auto"] = true;
        REQUIRE(put(item).status == 200);
        const auto before = h.store.document();
        const auto preview = api.get_schedule_preview("all", "");
        REQUIRE(preview.status == 200);
        const auto pick = Json::parse(preview.body).at("entries").at(0);
        CHECK(pick.at("overrides").at("plan_index") == 0);
        CHECK(pick.at("note") == "A");
        CHECK(pick.at("next_change_at").is_null());
        CHECK(pick.at("level") == "warning");
        CHECK(pick.at("run") == true);
        CHECK(logs.empty());
        REQUIRE(h.stub->async_connect({ "adb", "127.0.0.1:5555" }) > 0);
        REQUIRE(eventually_true([&] { return h.stub->connected(); }));
        const auto reply = api.start(R"({"mode":"from_here","index":0})");
        REQUIRE(reply.status == 202);
        const auto result = Json::parse(reply.body);
        CHECK_FALSE(result.contains("skipped_indices"));
        CHECK(result.at("decisions").at(0).at("level") == "warning");
        REQUIRE(logs.size() == 1);
        CHECK(logs[0].at("kind") == "infrast_plan_fallback");
        CHECK(logs[0].at("level") == "warning");
        CHECK(logs[0].at("params").at("index") == 0);
        CHECK(h.stub->params_snapshot().at(0).at("plan_index") == 0);
        CHECK(h.store.document() == before);
    }
    SUBCASE("自动时段：运行中不能切换方案或补写下标，热更新与回滚沿用本轮结果")
    {
        maaweb::test::write_text(builtin_file,
            R"({"plans":[{},{"name":"B","period":[["00:00","23:59"]]}]})");
        auto item = entry("builtin/153_layout_3_times_a_day.json", 0);
        item["params"].erase("plan_index");
        item["gui"]["infrast"]["plan_auto"] = true;
        REQUIRE(put(item).status == 200);
        const auto before = h.store.document();
        auto decision = tasks::resolve_infrast(item, { });
        REQUIRE_FALSE(tasks::prepare_infrast_plan(item, 1798853400000LL, h.infrast_resolver, decision));
        const auto id = h.stub->append_task("Infrast", item.at("params"));
        REQUIRE(id > 0);
        tasks::ActiveTaskInfo active { 0, "Infrast", id, "running" };
        active.decision = decision;
        h.tracker.register_active_tasks({ active });
        h.stub->fault = RecordingStub::Fault::Running;
        auto changed = item;
        changed["gui"]["infrast"]["plan_auto"] = false;
        CHECK(put(changed).status == 409);
        auto config = before;
        maaweb::test::write_text(builtin_file.parent_path() / "other.json", R"({"plans":[{},{}]})");
        config["task_queue"][0]["params"]["filename"] = "builtin/other.json";
        const auto switched = api.put_config(config.dump());
        CHECK(switched.status == 409);
        CHECK(Json::parse(switched.body).at("error") == "task_params_rejected");
        changed = item;
        changed["params"]["plan_index"] = 1;
        const auto rejected = api.put_task_params(0, changed.dump());
        CHECK(rejected.status == 409);
        CHECK(Json::parse(rejected.body).at("error") == "task_params_rejected");
        CHECK(h.stub->updated_snapshot().empty());
        // 模拟时间变化后首项命中，不能重选。
        maaweb::test::write_text(builtin_file, R"({"plans":[{"period":[["00:00","23:59"]]},{}]})");
        changed = item;
        changed["params"]["threshold"] = 0.5;
        {
            tasks::LiveParamUpdates updates;
            REQUIRE_FALSE(updates.apply_one(*h.adapter, h.tracker, 0, changed, item.at("params"),
                "Official", h.infrast_resolver));
        }
        const auto sent = h.stub->updated_snapshot();
        REQUIRE(sent.size() == 2);
        for (const auto& params : sent) {
            CHECK(params.at("plan_index") == 1);
            CHECK(params.at("filename") == absolute);
        }
        CHECK(h.store.document() == before);
    }
    SUBCASE("跨午夜时段：手动与自动均拒绝写入，已保存的方案变坏时拒绝预览和启动")
    {
        auto item = entry(absolute, 0);
        item["gui"]["infrast"]["plan_auto"] = true;
        REQUIRE(put(item).status == 200);
        maaweb::test::write_text(builtin_file, R"({"plans":[{"period":[["23:00","0:00"]]}]})");
        entry_error(put(item), "params.filename", "invalid_infrast_plan");
        entry_error(put(entry(absolute, 0)), "params.filename", "invalid_infrast_plan");
        CHECK(api.get_schedule_preview("all", "").status == 409);
        CHECK(api.start("").status == 409);
        CHECK(logs.empty());
        CHECK(h.stub->appended_types().empty());
    }
    SUBCASE("启动：预检通过后按绝对路径追加，配置仍保存逻辑 ID")
    {
        REQUIRE(put(entry("builtin/153_layout_3_times_a_day.json", 1)).status == 200);
        REQUIRE(h.stub->async_connect({ "adb", "127.0.0.1:5555" }) > 0);
        REQUIRE(eventually_true([&] { return h.stub->connected(); }));
        const auto reply = api.start("");
        REQUIRE(reply.status == 202);
        CHECK(Json::parse(reply.body).at("started") == true);
        REQUIRE(h.stub->appended_types() == std::vector<std::string> { "Infrast" });
        const auto params = h.stub->params_snapshot();
        REQUIRE(params.size() == 1);
        CHECK(params[0].at("filename") == absolute);
        CHECK(params[0].at("plan_index") == 1);
        CHECK(h.store.document().at("task_queue").at(0).at("params").at("filename")
            == "builtin/153_layout_3_times_a_day.json");
    }
    SUBCASE("启动预检：方案文件缺失返回 409 且不追加任务")
    {
        REQUIRE(put(entry("builtin/153_layout_3_times_a_day.json", 0)).status == 200);
        REQUIRE(h.stub->async_connect({ "adb", "127.0.0.1:5555" }) > 0);
        REQUIRE(eventually_true([&] { return h.stub->connected(); }));
        std::filesystem::remove(builtin_file);
        const auto reply = api.start("");
        CHECK(reply.status == 409);
        CHECK(Json::parse(reply.body)
            == Json { { "error", "infrast_plan_unavailable" }, { "params", { { "index", 0 } } } });
        CHECK(h.stub->appended_types().empty());
    }
    SUBCASE("运行中改参：下发与回滚都展开为绝对路径，解析失败不下发")
    {
        const auto old_params = entry("builtin/153_layout_3_times_a_day.json", 1).at("params");
        const auto task_id = h.stub->append_task("Infrast", old_params);
        REQUIRE(task_id > core::kInvalidTaskId);
        h.tracker.register_active_tasks({ { 0, "Infrast", task_id, "running" } });
        {
            tasks::LiveParamUpdates updates;
            REQUIRE_FALSE(updates.apply_one(*h.adapter, h.tracker, 0,
                entry("builtin/153_layout_3_times_a_day.json", 0), old_params, "Official",
                h.infrast_resolver));
            const auto updated = h.stub->updated_snapshot();
            REQUIRE(updated.size() == 1);
            CHECK(updated[0].at("filename") == absolute);
            CHECK(updated[0].at("plan_index") == 0);
        }
        // 未 commit 即析构：回滚快照同样展开为绝对路径。
        const auto rolled_back = h.stub->updated_snapshot();
        REQUIRE(rolled_back.size() == 2);
        CHECK(rolled_back.back().at("filename") == absolute);
        CHECK(rolled_back.back().at("plan_index") == 1);

        tasks::LiveParamUpdates rejected;
        const auto error = rejected.apply_one(*h.adapter, h.tracker, 0, entry("/etc/passwd", 0),
            old_params, "Official", h.infrast_resolver);
        REQUIRE(error.has_value());
        CHECK(error->kind == tasks::QueueControlError::Kind::InfrastPlan);
        CHECK(error->index == 0);
        CHECK(h.stub->updated_snapshot().size() == 2);

        // 新参数可用，旧文件失效：没有可用的回滚快照时也不能先下发。
        auto missing = old_params;
        missing["filename"] = "builtin/missing.json";
        const auto no_rollback = rejected.apply_one(*h.adapter, h.tracker, 0,
            entry("builtin/153_layout_3_times_a_day.json", 0), missing, "Official",
            h.infrast_resolver);
        REQUIRE(no_rollback);
        CHECK(no_rollback->kind == tasks::QueueControlError::Kind::InfrastPlan);
        CHECK(no_rollback->reason == "infrast_plan_not_found");
        CHECK(h.stub->updated_snapshot().size() == 2);
    }
}

TEST_CASE("Infrast：锁外读取时段，预览和启动均拒绝并发修改前的决定")
{
    using Json = nlohmann::json;
    Harness h;
    REQUIRE(h.store.apply_task_queue(Json::parse(R"([
        {"type":"Infrast","params":{"mode":10000,"filename":"builtin/test.json","facility":["Mfg"]},
         "gui":{"infrast":{"plan_auto":true}}}
    ])"))
            .ok);
    h.infrast_resolver = [&](std::string_view, std::string&) {
        const auto changed = std::async(std::launch::async, [&] {
            std::unique_lock lock(h.runtime_mutex, std::try_to_lock);
            return lock.owns_lock() && h.store.apply_task_queue(Json::array()).ok;
        }).get();
        REQUIRE(changed);
        return tasks::InfrastPlanTarget { "builtin/test.json", "/test.json", 1, { { } } };
    };
    auto ctx = h.context();
    ctx.publish_skip = [](const Json&) { FAIL("不能发布已失效的回落告警"); };
    http::HttpServerConfig api;
    http::bind_control_api(api, ctx);
    bool preview = false;
    SUBCASE("预览") { preview = true; }
    SUBCASE("启动") { }
    const auto reply = preview ? api.get_schedule_preview("all", "") : api.start("");
    CHECK(reply.status == 409);
    CHECK(Json::parse(reply.body).at("error") == "task_structure_locked");
    CHECK(h.stub->appended_types().empty());
    CHECK_FALSE(h.coordinator->pending());
}

TEST_CASE("EntryDecision：锁外取快照，复核后按原下标发布库存告警")
{
    using Json = nlohmann::json;
    Harness h;
    REQUIRE(h.stub->async_connect({ "adb", "127.0.0.1:5555" }) > 0);
    REQUIRE(eventually_true([&] { return h.stub->connected(); }));
    const Json queue = Json::parse(R"([
        {"type":"Award","enabled":true,"params":{}},
        {"type":"Fight","enabled":true,"params":{},"gui":{"fight":{"inventory_target":{"id":"30013","count":5}}}}
    ])");
    REQUIRE(h.store.apply_task_queue(queue).ok);
    const auto before = h.store.document();
    const auto now = h.now_ms();
    Json logs = Json::array();
    auto ctx = h.context();
    ctx.publish_skip = [&](const Json& payload) { logs.push_back(payload); };
    http::HttpServerConfig api;
    http::bind_control_api(api, ctx);

    SUBCASE("队列变化时不发布旧决策，也不追加任务")
    {
        h.now_ms = [&] {
            // 模拟另一请求在读取目录期间保存队列。若仍持有 runtime_mutex，测试直接失败而不死锁。
            const auto saved = std::async(std::launch::async, [&] {
                std::unique_lock lock(h.runtime_mutex, std::try_to_lock);
                return lock.owns_lock() && h.store.apply_task_queue(Json::array()).ok;
            }).get();
            REQUIRE(saved);
            return now;
        };
        const auto reply = api.start("");
        CHECK(reply.status == 409);
        CHECK(Json::parse(reply.body).at("error") == "task_structure_locked");
        CHECK(h.store.document().at("task_queue").empty());
        CHECK(logs.empty());
        CHECK(h.stub->appended_types().empty());
    }
    SUBCASE("识别接口与启动预检使用同一份库存快照")
    {
        http::bind_recognition_api(api, ctx);
        maaweb::test::write_text(h.dir.path / "data/depot/stub/Official.json",
            R"({"synced_at":"2026-12-27T20:00:00Z","items":{"30013":2}})");
        const auto depot = api.get_depot();
        REQUIRE(depot.status == 200);
        CHECK(Json::parse(depot.body).at("items").at("30013") == 2);
        REQUIRE(api.start("").status == 202);
        CHECK(logs.empty());
        REQUIRE(h.stub->appended_types() == std::vector<std::string> { "Award", "Fight" });
        CHECK(h.stub->params_snapshot().at(1).at("drops") == Json { { "30013", 3 } });
    }
    SUBCASE("部分跳过仍执行其他类型，库存不可用保留 warning 与快照时间")
    {
        const auto reply = api.start("");
        REQUIRE(reply.status == 202);
        CHECK(Json::parse(reply.body).at("skipped_indices") == Json::array({ 1 }));
        CHECK(h.stub->appended_types() == std::vector<std::string> { "Award" });
        REQUIRE(logs.size() == 1);
        CHECK(logs[0] == Json {
                  { "task_chain", "Fight" },
                  { "task_id", 0 },
                  { "ts", now },
                  { "kind", "fight_inventory_unavailable" },
                  { "level", "warning" },
                  { "params", { { "index", 1 } } },
              });
        CHECK(h.store.document() == before);
    }
}

TEST_CASE("执行记录：Mall 与 Award 预览、直接启动和自动连接共用本轮门控，不跳过其它任务")
{
    using Json = nlohmann::json;
    namespace schedule = maaweb::webui::schedule;
    Harness h;
    h.set_connection(connection_doc("127.0.0.1:5555"));
    // Fight 触发固定时刻的关卡快照，随后在同一游戏历上评估每日与月度记录。
    REQUIRE(h.store.apply_task_queue(Json::parse(R"([
        {"type":"Fight","params":{}},
        {"type":"Mall","params":{"credit_fight":true,"shopping":true}},
        {"type":"Award","params":{"mail":true},"gui":{"award":{"green_ticket_store":true,"red_ticket_store":true}}}
    ])"))
            .ok);
    const auto now = h.now_ms();
    REQUIRE(h.store.apply_task_records(1,
        { { "credit_fight", schedule::make_record(schedule::RecordPeriod::Day, now, "Official") } }));
    REQUIRE(h.store.apply_task_records(2,
        { { "green", schedule::make_record(schedule::RecordPeriod::Month, now, "Official") } }));
    http::HttpServerConfig api;
    http::bind_control_api(api, h.context());
    http::bind_config_api(api, h.context(), { });
    bool connected = false;
    SUBCASE("直接启动")
    {
        REQUIRE(h.stub->async_connect({ "adb", "127.0.0.1:5555" }) > 0);
        REQUIRE(eventually_true([&] { return h.stub->connected(); }));
        connected = true;
    }
    SUBCASE("自动连接") { h.coordinator->start(); }
    SUBCASE("自动连接期间忽略 PUT 中的旧记录")
    {
        h.stub->fault = RecordingStub::Fault::PauseConnect;
        REQUIRE(api.start("").status == 202);
        REQUIRE(h.coordinator->pending());
        auto incoming = h.store.document();
        incoming["task_queue"][1].erase("gui");
        incoming["task_queue"][2]["gui"]["award"]["records"] = false;
        const auto reply = api.put_config(incoming.dump());
        REQUIRE(reply.status == 200);
        CHECK(Json::parse(reply.body).at("config") == h.store.document());
        CHECK(schedule::task_records(h.store.document()["task_queue"][1]).contains("credit_fight"));
        return;
    }

    const auto before = h.store.document();
    const auto preview = api.get_schedule_preview("all", "");
    REQUIRE(preview.status == 200);
    const auto entries = Json::parse(preview.body).at("entries");
    REQUIRE(entries.size() == 3);
    CHECK(entries[1]["run"] == true);
    CHECK(entries[1]["overrides"] == Json { { "credit_fight", false } });
    CHECK(entries[2]["run"] == true);
    CHECK(entries[2]["overrides"]["green_ticket_floor1"] == false);
    CHECK(entries[2]["overrides"]["red_ticket_module_data_block"] == true);
    CHECK(h.stub->appended_types().empty());
    const auto start = api.start("");
    REQUIRE(start.status == 202);
    CHECK(Json::parse(start.body).at("started") == connected);
    CHECK_FALSE(Json::parse(start.body).contains("skipped_indices"));
    REQUIRE(eventually_true([&] { return h.stub->params_snapshot().size() == 3; }));
    const auto appended = h.stub->params_snapshot();
    for (const auto index : { 1, 2 }) {
        auto expected = before["task_queue"][index]["params"];
        expected.update(entries[index]["overrides"]);
        CHECK(appended.at(index) == expected);
    }
    CHECK(h.store.document() == before);
}

TEST_CASE("执行记录：Stub 自动连接后写回，连续启动按日和月门控，告警商店下次继续兑换")
{
    using Json = nlohmann::json;
    namespace schedule = maaweb::webui::schedule;
    auto config = maaweb::test::fast_stub();
    config.green = core::StubConfig::Exchange::Underfunded;
    config.yellow_balance_unrecognized = true;
    std::atomic<std::int64_t> now { 1798401600000LL };
    Harness h(config, [&] { return now.load(); });
    h.now_ms = [&] { return now.load(); };
    h.start_with_records();
    // Fight 让启动和预览共享固定的关卡时钟。
    REQUIRE(h.store.apply_task_queue(Json::parse(R"([
        {"type":"Fight","params":{}},
        {"type":"Mall","params":{"credit_fight":true},"gui":{"mall":{"visit_friends_once_a_day":true}}},
        {"type":"Award","gui":{"award":{"green_ticket_store":true,"yellow_ticket_store":true,"red_ticket_store":true}}}
    ])"))
            .ok);
    http::HttpServerConfig api;
    http::bind_control_api(api, h.context());
    const auto run = [&](std::size_t round) {
        const auto reply = api.start("");
        REQUIRE(reply.status == 202);
        CHECK(Json::parse(reply.body).at("started") == (round > 1));
        REQUIRE(eventually_true([&] {
            return h.log.by_type("completed").size() == round && !h.stub->running();
        }));
    };
    run(1);
    const auto preview = api.get_schedule_preview("all", "");
    REQUIRE(preview.status == 200);
    const auto entries = Json::parse(preview.body).at("entries");
    CHECK(entries[1]["overrides"] == Json { { "credit_fight", false }, { "visit_friends", false } });
    CHECK(entries[2]["overrides"]["green_ticket_floor1"] == true);
    CHECK(entries[2]["overrides"]["yellow_ticket_headhunting_permit"] == true);
    CHECK(entries[2]["overrides"]["red_ticket_module_data_block"] == false);
    const auto saved = h.store.document().at("task_queue");
    CHECK(schedule::task_records(saved[1]).size() == 2);
    CHECK(schedule::task_records(saved[2]).size() == 1);
    CHECK(schedule::task_records(saved[2]).contains("red"));

    run(2);
    const auto count = [&](const char* kind) {
        const auto events = h.log.by_type("subtask");
        return std::ranges::count_if(events, [&](const Json& event) { return event.at("kind") == kind; });
    };
    CHECK(count("credit_fight_completed") == 1);
    CHECK(count("visit_completed") == 1);
    CHECK(count("award_monthly_red_completed") == 1);
    CHECK(count("award_monthly_green_underfunded") == 2);
    CHECK(count("award_monthly_yellow_balance_unrecognized") == 2);
    now = schedule::next_yj_day_ms(now, "Official");
    run(3);
    CHECK(count("credit_fight_completed") == 2);
    CHECK(count("award_monthly_red_completed") == 1);
    now = schedule::next_yj_month_ms(now, "Official");
    run(4);
    CHECK(count("visit_completed") == 3);
    CHECK(count("award_monthly_red_completed") == 2);
    h.writer->flush();
    CHECK(schedule::task_records(h.store.document()["task_queue"][2])["red"]["at_ms"] == now.load());
}

TEST_CASE("执行记录：禁用项 once 启动，预览与再次启动都等待已入槽的慢写")
{
    using namespace std::chrono_literals;
    using Json = nlohmann::json;
    std::binary_semaphore writing(0), resume(0), waiting(0);
    Harness h(1ms, false);
    h.start_with_records([&](const tasks::RecordTarget& target, Json patch) {
        writing.release();
        if (resume.try_acquire_for(5s))
            h.store.apply_task_records(target.index, std::move(patch), target.ids);
    });
    REQUIRE(h.store.apply_task_queue(Json::parse(R"([
        {"type":"Mall","enabled":false,"params":{"credit_fight":true,"visit_friends":false}}
    ])"))
            .ok);
    http::HttpServerConfig api;
    auto ctx = h.context();
    ctx.flush_task_records = [&] {
        if (!h.log.by_type("completed").empty())
            waiting.release();
        h.writer->flush();
    };
    http::bind_control_api(api, ctx);
    const std::string once = R"({"mode":"once","index":0})";
    REQUIRE(api.start(once).status == 202);
    REQUIRE(writing.try_acquire_for(2s));
    REQUIRE(eventually_true([&] { return !h.log.by_type("completed").empty() && !h.stub->running(); }));
    bool preview = false;
    SUBCASE("预览") { preview = true; }
    SUBCASE("连续启动") { }
    auto pending = std::async(std::launch::async, [&] {
        return preview ? api.get_schedule_preview("once", "0") : api.start(once);
    });
    CHECK(waiting.try_acquire_for(2s));
    CHECK(pending.wait_for(20ms) == std::future_status::timeout);
    resume.release();
    const auto reply = pending.get();
    if (preview) {
        REQUIRE(reply.status == 200);
        CHECK(Json::parse(reply.body)["entries"][0]["overrides"]["credit_fight"] == false);
    } else {
        REQUIRE(reply.status == 202);
        CHECK(h.stub->params_snapshot().at(1).at("credit_fight") == false);
    }
}

TEST_CASE("执行记录：运行中更改购买目标不影响本轮下发，旧目标有日志但不恢复记录")
{
    using namespace std::chrono_literals;
    using Json = nlohmann::json;
    namespace schedule = maaweb::webui::schedule;
    Harness h(10ms, false);
    h.start_with_records();
    const auto queue = Json::parse(R"([
        {"type":"Award","gui":{"award":{"green_ticket_store":true,"yellow_ticket_store":true,"red_ticket_store":true}}}
    ])");
    REQUIRE(h.store.apply_task_queue(queue).ok);
    http::HttpServerConfig api;
    http::bind_control_api(api, h.context());
    http::bind_tasks_api(api, h.context());
    REQUIRE(api.start("").status == 202);
    REQUIRE(eventually_true([&] { return h.tracker.current_chain() == "Award"; }));
    auto incoming = queue;
    auto& prefs = incoming[0]["gui"]["award"];
    prefs["green_ticket_floor2_recruitment_permit"] = false;
    prefs["yellow_ticket_store"] = false;
    REQUIRE(api.put_tasks(Json { { "queue", incoming } }.dump()).status == 200);
    CHECK(h.stub->updated_snapshot().empty());
    REQUIRE(eventually_true([&] { return !h.log.by_type("completed").empty(); }));
    h.writer->flush();
    const auto events = h.log.by_type("subtask");
    CHECK(std::ranges::any_of(events, [](const Json& event) {
        return event.at("kind") == "award_monthly_green_completed";
    }));
    const auto records = schedule::task_records(h.store.document()["task_queue"][0]);
    CHECK_FALSE(records.contains("green"));
    CHECK(records.contains("yellow"));
    CHECK(records.contains("red"));
}
