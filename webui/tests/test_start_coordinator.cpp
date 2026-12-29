// 自动连接→启动协调器契约测试（M3.5）：
// 保存配置解析、连接成功后续跑队列、连接失败上报 start_failed、连接中取消不启动任务，
// 以及未配置连接拒绝。
#include "bus/event_bus.h"
#include "bus/event_normalizer.h"
#include "config/config_store.h"
#include "core/core_stub.h"
#include "http/http_api.h"
#include "tasks/connect_request.h"
#include "tasks/start_coordinator.h"
#include "tasks/task_run_tracker.h"

#include <doctest/doctest.h>
#include <nlohmann/json.hpp>

#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

namespace core = maaweb::webui::core;
namespace tasks = maaweb::webui::tasks;
namespace cfg = maaweb::webui::config;
namespace bus = maaweb::webui::bus;
namespace http = maaweb::webui::http;

std::filesystem::path make_temp_dir()
{
    static int counter = 0;
    const auto dir = std::filesystem::temp_directory_path()
        / ("maaweb-autostart-test-" + std::to_string(std::random_device { }()) + "-"
            + std::to_string(++counter));
    std::filesystem::create_directories(dir);
    return dir;
}

struct TempDir {
    std::filesystem::path path;
    TempDir()
        : path(make_temp_dir())
    {
    }
    ~TempDir()
    {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
};

bool eventually_true(const std::function<bool()>& probe,
    std::chrono::milliseconds timeout = std::chrono::milliseconds(5000))
{
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < deadline) {
        if (probe()) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return probe();
}

struct RecordingStub : public core::CoreStub {
    using CoreStub::CoreStub;

    mutable std::mutex mutex;
    std::vector<std::string> appended;
    std::vector<nlohmann::json> appended_params;
    nlohmann::json connection_extras = nlohmann::json::object();

    bool set_connection_extras(std::string_view name, const nlohmann::json& extras) override
    {
        connection_extras[name] = extras;
        return CoreStub::set_connection_extras(name, extras);
    }

    core::TaskId append_task(std::string_view type, const nlohmann::json& params) override
    {
        {
            std::lock_guard lock(mutex);
            appended.emplace_back(type);
            appended_params.push_back(params);
        }
        return CoreStub::append_task(type, params);
    }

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
        { "adb_path", "adb" },
        { "address", address },
        { "client_type", "Official" },
        { "touch_mode", "adb" },
    };
}

struct Harness {
    TempDir dir;
    cfg::ConfigStore store;
    tasks::TaskRunTracker tracker;
    bus::EventNormalizer normalizer;
    EventLog log;
    std::mutex runtime_mutex;
    std::unique_ptr<bus::EventBus> event_bus;
    std::unique_ptr<tasks::StartCoordinator> coordinator;
    std::unique_ptr<core::MaaCoreAdapter> adapter;
    RecordingStub* stub = nullptr;

    explicit Harness(std::chrono::milliseconds step = std::chrono::milliseconds(20))
        : store(dir.path / "maaweb.json")
        , normalizer(tracker)
    {
        REQUIRE(store.load_and_init().ok);
        REQUIRE(store.apply(store.document()).ok);
        event_bus = std::make_unique<bus::EventBus>(log.sink(), nullptr,
            [this](const bus::RawEvent& raw) { return normalizer.normalize(raw); });
        bus::EventBus* const bus_ptr = event_bus.get();
        auto owned = std::make_unique<RecordingStub>(
            core::CoreCallbacks { [bus_ptr](core::AsstMsgId msg, std::string_view details) {
                bus_ptr->publish_raw(msg, details);
            } },
            core::StubConfig { step });
        stub = owned.get();
        adapter = std::move(owned);
        REQUIRE(adapter->load(core::CorePaths { }).ok);
        coordinator = std::make_unique<tasks::StartCoordinator>(
            store, adapter, tracker, runtime_mutex);
        tasks::StartCoordinator* const coordinator_ptr = coordinator.get();
        event_bus->add_listener(
            [coordinator_ptr](const std::string& type, const nlohmann::json& payload) {
                coordinator_ptr->on_event(type, payload);
            });
        coordinator->set_event_publisher(
            [bus_ptr](const std::string& type, const nlohmann::json& payload) {
                bus_ptr->publish(type, payload);
            });
        event_bus->start();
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

    void set_connection(const nlohmann::json& conn)
    {
        nlohmann::json doc = store.document();
        doc["connection"] = conn;
        REQUIRE(store.apply(doc).ok);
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
    CHECK(request->touch_mode == "adb");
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
    const std::function<void()> shutdown;
    http::HttpServerConfig api;
    http::bind_control_api(api, { h.runtime_mutex, h.store, h.adapter, h.tracker, *h.coordinator, shutdown });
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
    CHECK(request->touch_mode == "adb");
    CHECK(request->config == "General");
    CHECK_FALSE(request->extras.has_value());
    CHECK(api.connect(fields.dump()).status == 202);
    CHECK(h.stub->connection_extras.empty());

    fields["touch_mode"] = " MaaFw ";
    fields["extras"] = { { "control_unit", "MaaLinuxControlUnit" } };
    CHECK(api.connect(fields.dump()).status == 202);
    CHECK(h.stub->connection_extras.at("MaaFw") == fields["extras"]);
}

TEST_CASE("StartCoordinator：未配置连接拒绝 begin，不进入 pending")
{
    Harness harness;
    core::AsyncCallId call_id = 0;
    const auto error
        = harness.coordinator->begin(enabled_queue(), tasks::StartSelection { }, call_id);
    CHECK(error == tasks::AutoStartError::NotConfigured);
    CHECK(call_id == core::kInvalidAsyncCallId);
    CHECK_FALSE(harness.coordinator->pending());
    CHECK(harness.stub->appended_types().empty());
}

TEST_CASE("StartCoordinator：自动连接成功后按队列启动任务")
{
    Harness harness;
    harness.coordinator->start();
    harness.set_connection(connection_doc("127.0.0.1:5555"));
    auto doc = harness.store.document();
    doc["game"] = { { "client_type", "YoStarEN" } };
    REQUIRE(harness.store.apply(doc).ok);

    core::AsyncCallId call_id = 0;
    REQUIRE(harness.coordinator->begin(enabled_queue(), tasks::StartSelection { }, call_id)
        == tasks::AutoStartError::None);
    CHECK(call_id > 0);
    CHECK(harness.coordinator->pending());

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

TEST_CASE("StartCoordinator：连接失败上报 start_failed(connect) 且不启动任务")
{
    Harness harness;
    harness.coordinator->start();
    harness.set_connection(connection_doc(std::string(core::kStubFailAddress)));

    core::AsyncCallId call_id = 0;
    REQUIRE(harness.coordinator->begin(enabled_queue(), tasks::StartSelection { }, call_id)
        == tasks::AutoStartError::None);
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

TEST_CASE("StartCoordinator：worker 启动前收到的连接失败不会被后续无关连接挤掉")
{
    Harness harness(std::chrono::milliseconds(0));
    harness.set_connection(connection_doc(std::string(core::kStubFailAddress)));
    core::AsyncCallId call_id = 0;
    constexpr int unrelated = 12;
    {
        std::lock_guard lock(harness.runtime_mutex);
        REQUIRE(harness.coordinator->begin(enabled_queue(), {}, call_id)
            == tasks::AutoStartError::None);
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

TEST_CASE("StartCoordinator：连接中取消后不启动任务（连接可能稍后自然完成）")
{
    Harness harness(std::chrono::milliseconds(40));
    harness.coordinator->start();
    harness.set_connection(connection_doc("127.0.0.1:5555"));

    core::AsyncCallId call_id = 0;
    REQUIRE(harness.coordinator->begin(enabled_queue(), tasks::StartSelection { }, call_id)
        == tasks::AutoStartError::None);
    CHECK(harness.coordinator->pending());
    CHECK(harness.coordinator->cancel_pending());
    CHECK_FALSE(harness.coordinator->pending());
    CHECK_FALSE(harness.coordinator->cancel_pending());

    // 连接请求仍在 core 后台完成，但协调器丢弃结果、不追加/启动任务
    CHECK(eventually_true([&] { return harness.stub->connected(); }));
    std::this_thread::sleep_for(std::chrono::milliseconds(80));
    CHECK(harness.stub->appended_types().empty());
    CHECK_FALSE(harness.stub->running());
    CHECK(harness.log.by_type("start_failed").empty());
}
