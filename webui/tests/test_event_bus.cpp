// M1 事件总线契约测试（Q6a 纯逻辑）：按序消费、{type,payload} 透传、
// drain 后清空、停机 join 不悬挂。观测通道 = 注入的广播 sink、监听者与
// 内存 events logger（ostream sink）；总线不依赖 HttpServer。
#include "bus/event_bus.h"
#include "bus/event_normalizer.h"
#include "tasks/task_run_tracker.h"

#include <doctest/doctest.h>
#include <nlohmann/json.hpp>
#include <spdlog/sinks/ostream_sink.h>
#include <spdlog/spdlog.h>

#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using RecordedEvent = std::pair<std::string, nlohmann::json>;

// 与 events.log 同构的内存落盘：一行一 JSON 帧，pattern 仅 %v
std::shared_ptr<spdlog::logger> memory_events_log(std::ostringstream& stream)
{
    auto sink = std::make_shared<spdlog::sinks::ostream_sink_mt>(stream);
    sink->set_pattern("%v");
    auto logger = std::make_shared<spdlog::logger>("test-events", std::move(sink));
    logger->set_level(spdlog::level::debug);
    return logger;
}

maaweb::webui::bus::EventBus::EventSink recording_sink(std::vector<RecordedEvent>& out)
{
    return [&out](const std::string& type, const nlohmann::json& payload) {
        out.emplace_back(type, payload);
    };
}

struct Collector {
    std::mutex mutex;
    std::condition_variable cv;
    std::vector<RecordedEvent> events;

    maaweb::webui::bus::EventBus::EventSink sink()
    {
        return [this](const std::string& type, const nlohmann::json& payload) {
            {
                std::lock_guard lock(mutex);
                events.emplace_back(type, payload);
            }
            cv.notify_all();
        };
    }

    bool wait_for(std::size_t count)
    {
        std::unique_lock lock(mutex);
        return cv.wait_for(lock, std::chrono::seconds(2),
            [this, count] { return events.size() >= count; });
    }

    std::vector<RecordedEvent> snapshot()
    {
        std::lock_guard lock(mutex);
        return events;
    }
};

// raw 归一化测试用的装配：固定时钟 1000ms，tracker 生命周期覆盖 bus
struct RawHarness {
    maaweb::webui::tasks::TaskRunTracker tracker;
    maaweb::webui::bus::EventNormalizer normalizer { tracker, [this] { return now; } };

    int64_t now = 1000;

    maaweb::webui::bus::RawNormalizer fn()
    {
        return [this](const maaweb::webui::bus::RawEvent& raw) { return normalizer.normalize(raw); };
    }
};

} // namespace

TEST_CASE("publish 后 drain_once 按序消费且 {type,payload} 透传")
{
    std::ostringstream stream;
    std::vector<RecordedEvent> broadcast;
    maaweb::webui::bus::EventBus bus { recording_sink(broadcast), memory_events_log(stream) };

    bus.publish("task_chain", nlohmann::json { { "chain", "StartUp" }, { "state", "running" } });
    bus.publish("subtask", nlohmann::json { { "name", "StartUp" } });
    bus.publish("completed", nlohmann::json { { "result", "ok" } });

    CHECK(bus.drain_once());
    CHECK(bus.drain_once());
    CHECK(bus.drain_once());
    CHECK_FALSE(bus.drain_once()); // 队列已空

    // 落盘流即消费序列：三条 JSONL，顺序与入队一致，字段无损
    std::istringstream lines { stream.str() };
    std::string line;
    std::getline(lines, line);
    CHECK(nlohmann::json::parse(line)
        == nlohmann::json { { "type", "task_chain" },
            { "data", { { "chain", "StartUp" }, { "state", "running" } } } });
    std::getline(lines, line);
    CHECK(nlohmann::json::parse(line)
        == nlohmann::json { { "type", "subtask" }, { "data", { { "name", "StartUp" } } } });
    std::getline(lines, line);
    CHECK(nlohmann::json::parse(line)
        == nlohmann::json { { "type", "completed" }, { "data", { { "result", "ok" } } } });
    CHECK_FALSE(std::getline(lines, line)); // 无第四行

    // 广播 sink 同步收到同序事件
    REQUIRE(broadcast.size() == 3);
    CHECK(broadcast[0] == RecordedEvent { "task_chain", nlohmann::json { { "chain", "StartUp" }, { "state", "running" } } });
    CHECK(broadcast[1] == RecordedEvent { "subtask", nlohmann::json { { "name", "StartUp" } } });
    CHECK(broadcast[2] == RecordedEvent { "completed", nlohmann::json { { "result", "ok" } } });
}

TEST_CASE("events_log 为空时跳过落盘仅广播（降级不炸）")
{
    std::vector<RecordedEvent> broadcast;
    maaweb::webui::bus::EventBus bus { recording_sink(broadcast), nullptr };

    bus.publish("heartbeat", nlohmann::json { { "ts", 1 } });
    CHECK(bus.drain_once());
    CHECK_FALSE(bus.drain_once());
    REQUIRE(broadcast.size() == 1);
    CHECK(broadcast[0].first == "heartbeat");
}

TEST_CASE("广播 sink 为空时跳过广播仅落盘")
{
    std::ostringstream stream;
    maaweb::webui::bus::EventBus bus { maaweb::webui::bus::EventBus::EventSink { },
        memory_events_log(stream) };

    bus.publish("heartbeat", nlohmann::json { { "ts", 2 } });
    CHECK(bus.drain_once());
    CHECK(stream.str().find("\"type\":\"heartbeat\"") != std::string::npos);
}

TEST_CASE("未 start 时 request_stop_and_drain 同步有界排空")
{
    std::ostringstream stream;
    std::vector<RecordedEvent> broadcast;
    maaweb::webui::bus::EventBus bus { recording_sink(broadcast), memory_events_log(stream) };

    for (int i = 0; i < 5; ++i) {
        bus.publish("heartbeat", nlohmann::json { { "ts", i } });
    }
    bus.request_stop_and_drain(); // 同步路径：残余全部消费
    CHECK(stream.str().find("\"type\":\"heartbeat\"") != std::string::npos);
    CHECK_FALSE(bus.drain_once()); // 已清空
}

TEST_CASE("publish_raw 归一化：msg → type 映射，payload 经 normalizer 并补 ts")
{
    std::ostringstream stream;
    std::vector<RecordedEvent> broadcast;
    RawHarness harness;
    maaweb::webui::bus::EventBus bus {
        recording_sink(broadcast), memory_events_log(stream), harness.fn()
    };

    // AsyncCallInfo(4) → async_call；payload parse 后补 daemon 归一化 ts
    bus.publish_raw(4, R"({"what":"Connect","async_call_id":1,"details":{"ret":true}})");
    CHECK(bus.drain_once());
    CHECK(nlohmann::json::parse(stream.str())
        == nlohmann::json { { "type", "async_call" },
            { "data",
                { { "what", "Connect" },
                    { "async_call_id", 1 },
                    { "details", { { "ret", true } } },
                    { "ts", 1000 } } } });
    REQUIRE(broadcast.size() == 1);
    CHECK(broadcast[0].first == "async_call");
}

TEST_CASE("publish_raw 未映射 msg / 非法 JSON / 过滤噪声：不广播，留痕按契约分派")
{
    std::ostringstream stream;
    std::vector<RecordedEvent> broadcast;
    std::vector<RecordedEvent> listened;
    RawHarness harness;
    maaweb::webui::bus::EventBus bus {
        recording_sink(broadcast), memory_events_log(stream), harness.fn()
    };
    bus.add_listener(recording_sink(listened));

    // ReportRequest(30000) 在五类映射表之外 → unmapped 留痕（含 msg 名称）
    bus.publish_raw(30000, R"({"x":1})");
    // 映射表内但 JSON 非法 → invalid 留痕
    bus.publish_raw(2, "{not-json");
    // 高频 ProcessTask 非精选步骤 → Filtered：不广播也不落盘
    bus.publish_raw(20001,
        R"({"taskchain":"Fight","taskid":1,"subtask":"ProcessTask","details":{"task":"SomeNoise"}})");
    CHECK(bus.drain_once());
    CHECK(bus.drain_once());
    CHECK(bus.drain_once());
    CHECK_FALSE(bus.drain_once());

    const std::string logged = stream.str();
    CHECK(logged.find("\"type\":\"unmapped\"") != std::string::npos);
    CHECK(logged.find("ReportRequest") != std::string::npos);
    CHECK(logged.find("\"type\":\"invalid\"") != std::string::npos);
    CHECK(logged.find("SomeNoise") == std::string::npos);
    // 未映射/非法/过滤事件不产生广播帧，也不通知监听者
    CHECK(broadcast.empty());
    CHECK(listened.empty());
}

TEST_CASE("add_listener 收到归一化事件，与广播 sink 同序")
{
    std::ostringstream stream;
    std::vector<RecordedEvent> broadcast;
    std::vector<RecordedEvent> listened;
    RawHarness harness;
    maaweb::webui::bus::EventBus bus {
        recording_sink(broadcast), memory_events_log(stream), harness.fn()
    };
    bus.add_listener(recording_sink(listened));

    bus.publish_raw(4, R"({"what":"Connect","async_call_id":7,"details":{"ret":true}})");
    bus.publish("task_chain", nlohmann::json { { "chain", "Fight" }, { "state", "running" } });

    CHECK(bus.drain_once());
    CHECK(bus.drain_once());
    REQUIRE(listened.size() == 2);
    CHECK(listened[0].first == "async_call");
    CHECK(listened[1].first == "task_chain");
    CHECK(listened[1].second == nlohmann::json { { "chain", "Fight" }, { "state", "running" } });
    CHECK(listened == broadcast);
}

TEST_CASE("start 后 request_stop_and_drain 干净停机（join 不悬挂）")
{
    std::ostringstream stream;
    std::vector<RecordedEvent> broadcast;
    maaweb::webui::bus::EventBus bus { recording_sink(broadcast), memory_events_log(stream) };

    bus.start();
    for (int i = 0; i < 10; ++i) {
        bus.publish("heartbeat", nlohmann::json { { "ts", i } });
    }

    // 返回即 join 完成：停机感知 ≤100ms 空闲粒度 + ≤200ms 有界排空，取 10x 余量
    const auto begin = std::chrono::steady_clock::now();
    bus.request_stop_and_drain();
    const auto elapsed = std::chrono::steady_clock::now() - begin;
    CHECK(elapsed < std::chrono::seconds(3));

    CHECK(stream.str().find("\"type\":\"heartbeat\"") != std::string::npos); // 残余已写盘
    CHECK_FALSE(bus.drain_once()); // 停机后队列不再接受消费亦无残余
}

TEST_CASE("normalizer 抛异常不终止 drain 线程，后续事件继续消费")
{
    std::ostringstream stream;
    Collector listened;
    maaweb::webui::bus::EventBus bus { nullptr, memory_events_log(stream),
        [](const maaweb::webui::bus::RawEvent& raw) -> maaweb::webui::bus::NormalizeOutput {
            if (raw.details == "boom") {
                throw std::runtime_error("normalizer failed");
            }
            return maaweb::webui::bus::NormalizeOutput {
                maaweb::webui::bus::NormalizeKind::Event,
                maaweb::webui::bus::Event { "normalized", { { "ok", true } } },
            };
        } };
    bus.add_listener(listened.sink());
    bus.start();

    bus.publish_raw(4, "boom");
    bus.publish_raw(4, R"({"ok":true})");

    REQUIRE(listened.wait_for(1));
    bus.request_stop_and_drain();
    CHECK(listened.snapshot()
        == std::vector<RecordedEvent> { { "normalized", { { "ok", true } } } });
}

TEST_CASE("广播与落盘抛异常不终止 drain 线程，后续事件继续消费")
{
    std::ostringstream stream;
    Collector broadcast;
    Collector listened;
    maaweb::webui::bus::EventBus bus {
        [broadcast = broadcast.sink()](const std::string& type, const nlohmann::json& payload) mutable {
            if (type == "bad_broadcast") {
                throw std::runtime_error("broadcast failed");
            }
            broadcast(type, payload);
        },
        memory_events_log(stream),
    };
    bus.add_listener(listened.sink());
    bus.start();

    bus.publish("bad_broadcast", nlohmann::json::object());
    // dump() 对非法 UTF-8 字符串抛 type_error，覆盖落盘路径
    bus.publish("bad_log", std::string("\xff", 1));
    bus.publish("after_errors", nlohmann::json { { "ok", true } });

    REQUIRE(listened.wait_for(1));
    bus.request_stop_and_drain();
    CHECK(broadcast.snapshot()
        == std::vector<RecordedEvent> {
            { "bad_log", std::string("\xff", 1) },
            { "after_errors", { { "ok", true } } },
        });
    CHECK(listened.snapshot()
        == std::vector<RecordedEvent> { { "after_errors", { { "ok", true } } } });
}
