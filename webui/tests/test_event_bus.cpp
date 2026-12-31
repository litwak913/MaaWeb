// 事件总线契约测试：后台 drain 按序消费、{type,payload} 透传、停机残余排空。
// 观测通道 = 注入的广播 sink、监听者与内存 events logger（ostream sink）；
// 条件变量等待精确条数，不用 sleep，也不依赖同步消费测试缝。
#include "bus/event_bus.h"
#include "bus/event_normalizer.h"
#include "capture_log.h"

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
#include <string_view>
#include <thread>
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

// 拒绝所有任务状态事件，其他消息应照常分发。
maaweb::webui::bus::EventNormalizer raw_normalizer()
{
    return maaweb::webui::bus::EventNormalizer {
        [](std::string_view, nlohmann::json&) { return false; }, [] { return 1000; }
    };
}

} // namespace

TEST_CASE("publish 经后台 drain 按序消费且 {type,payload} 透传")
{
    std::ostringstream stream;
    Collector broadcast;
    Collector listened;
    maaweb::webui::bus::EventBus bus {
        broadcast.sink(), memory_events_log(stream)
    };
    bus.add_listener(listened.sink());
    bus.start();

    bus.publish("task_chain", nlohmann::json { { "chain", "StartUp" }, { "state", "running" } });
    bus.publish("subtask", nlohmann::json { { "name", "StartUp" } });
    bus.publish("completed", nlohmann::json { { "result", "ok" } });

    REQUIRE(broadcast.wait_for(3));
    REQUIRE(listened.wait_for(3));
    bus.request_stop_and_drain();

    const std::vector<RecordedEvent> expected {
        { "task_chain", { { "chain", "StartUp" }, { "state", "running" } } },
        { "subtask", { { "name", "StartUp" } } },
        { "completed", { { "result", "ok" } } },
    };
    CHECK(broadcast.snapshot() == expected);
    CHECK(listened.snapshot() == expected);

    // 落盘流即消费序列：三条 JSONL，顺序与入队一致，字段无损
    std::istringstream lines { stream.str() };
    std::string line;
    for (const auto& [type, data] : expected) {
        REQUIRE(static_cast<bool>(std::getline(lines, line)));
        CHECK(nlohmann::json::parse(line) == nlohmann::json { { "type", type }, { "data", data } });
    }
    CHECK_FALSE(std::getline(lines, line));
}

TEST_CASE("events_log 为空时跳过落盘仅广播（降级不炸）")
{
    Collector broadcast;
    maaweb::webui::bus::EventBus bus { broadcast.sink(), nullptr };
    bus.start();

    bus.publish("heartbeat", nlohmann::json { { "ts", 1 } });
    REQUIRE(broadcast.wait_for(1));
    bus.request_stop_and_drain();

    CHECK(broadcast.snapshot() == std::vector<RecordedEvent> { { "heartbeat", { { "ts", 1 } } } });
}

TEST_CASE("publish_raw 归一化：msg → type 映射，payload 经 normalizer 并补 ts")
{
    std::ostringstream stream;
    Collector broadcast;
    maaweb::webui::bus::EventBus bus {
        broadcast.sink(), memory_events_log(stream), raw_normalizer()
    };
    bus.start();

    // AsyncCallInfo(4) → async_call；payload parse 后补 daemon 归一化 ts
    bus.publish_raw(4, R"({"what":"Connect","async_call_id":1,"details":{"ret":true}})");
    REQUIRE(broadcast.wait_for(1));
    bus.request_stop_and_drain();

    CHECK(nlohmann::json::parse(stream.str())
        == nlohmann::json { { "type", "async_call" },
            { "data",
                { { "what", "Connect" },
                    { "async_call_id", 1 },
                    { "details", { { "ret", true } } },
                    { "ts", 1000 } } } });
    CHECK(broadcast.snapshot() == std::vector<RecordedEvent> {
              { "async_call", { { "what", "Connect" }, { "async_call_id", 1 }, { "details", { { "ret", true } } }, { "ts", 1000 } } },
          });
}

TEST_CASE("publish_raw 未映射 msg / 非法 JSON / 过滤噪声：不广播，留痕按契约分派")
{
    std::ostringstream stream;
    Collector broadcast;
    Collector listened;
    maaweb::webui::bus::EventBus bus {
        broadcast.sink(), memory_events_log(stream), raw_normalizer()
    };
    bus.add_listener(listened.sink());
    bus.start();

    // InternalError(0) 在映射表之外 → unmapped 留痕（含 msg 名称）
    bus.publish_raw(0, R"({"x":1})");
    // 映射表内但 JSON 非法 → invalid 留痕
    bus.publish_raw(2, "{not-json");
    // 高频 ProcessTask 非精选步骤 → Filtered：不广播也不落盘
    bus.publish_raw(20001,
        R"({"taskchain":"Fight","taskid":1,"subtask":"ProcessTask","details":{"task":"SomeNoise"}})");
    // 队尾屏障：单线程按序消费，收到它即说明前三条已处理完
    bus.publish("drain_barrier", nlohmann::json::object());

    REQUIRE(listened.wait_for(1));
    bus.request_stop_and_drain();

    const std::string logged = stream.str();
    CHECK(logged.find("\"type\":\"unmapped\"") != std::string::npos);
    CHECK(logged.find("InternalError") != std::string::npos);
    CHECK(logged.find("\"type\":\"invalid\"") != std::string::npos);
    CHECK(logged.find("SomeNoise") == std::string::npos);
    // 未映射/非法/过滤事件不产生广播帧，也不通知监听者
    CHECK(broadcast.snapshot() == std::vector<RecordedEvent> { { "drain_barrier", nlohmann::json::object() } });
    CHECK(listened.snapshot() == broadcast.snapshot());
}

TEST_CASE("ReportRequest 只通知监听者，正常、畸形和异常路径均不记录敏感原文")
{
    maaweb::test::CaptureLog main_log;
    std::ostringstream stream;
    Collector broadcast;
    Collector listened;
    maaweb::webui::bus::EventBus bus {
        broadcast.sink(), memory_events_log(stream), raw_normalizer()
    };
    bus.add_listener([](const auto&, const auto&) { throw std::runtime_error("secret-error"); });
    bus.add_listener(listened.sink());
    bus.start();
    bus.publish_raw(30000, R"({"subtask":"ReportToPenguinStats","url":"https://penguin-stats.io/secret-path?secret-query","headers":{"Authorization":"secret-id"},"body":"secret-body"})");
    bus.publish_raw(30000, R"({"headers":"secret-header")");
    bus.publish_raw(30000, R"(["secret-array"])");
    bus.publish_raw(30000, R"({"subtask":"secret-name","url":"https://secret-user@invalid.test"})");
    REQUIRE(listened.wait_for(2));
    bus.request_stop_and_drain();
    CHECK(broadcast.snapshot().empty());
    const auto events = listened.snapshot();
    REQUIRE(events.size() == 2);
    CHECK(events.front().first == "report.request");
    CHECK(events.front().second.at("headers").at("Authorization") == "secret-id");
    CHECK(events.front().second.at("body") == "secret-body");
    CHECK(main_log.output.str().find("secret-") == std::string::npos);
    CHECK(stream.str().find("secret-") == std::string::npos);
    std::istringstream lines(stream.str());
    std::string line;
    REQUIRE(std::getline(lines, line).good());
    CHECK(nlohmann::json::parse(line) == nlohmann::json { { "type", "report.request" }, { "data", { { "subtask", "ReportToPenguinStats" }, { "url_host", "penguin-stats.io" } } } });
    for (int i = 0; i < 2; ++i) {
        REQUIRE(std::getline(lines, line).good());
        CHECK(nlohmann::json::parse(line) == nlohmann::json { { "type", "invalid" }, { "data", { { "msg", 30000 } } } });
    }
}

TEST_CASE("观察回调拒绝的任务事件不扇出，extra 与直接发布的事件仍按序送达")
{
    std::ostringstream stream;
    Collector broadcast;
    Collector listened;
    maaweb::webui::bus::EventBus bus {
        broadcast.sink(), memory_events_log(stream), raw_normalizer()
    };
    bus.add_listener(listened.sink());
    bus.start();

    using maaweb::webui::core::AsstMsg;
    using maaweb::webui::core::AsstMsgId;
    bus.publish_raw(static_cast<AsstMsgId>(AsstMsg::TaskChainStart), R"({"taskchain":"Fight","taskid":1})");
    bus.publish_raw(static_cast<AsstMsgId>(AsstMsg::TaskChainExtraInfo),
        R"({"taskchain":"Fight","taskid":1,"what":"RoutingRestart"})");
    bus.publish_raw(static_cast<AsstMsgId>(AsstMsg::AllTasksCompleted), R"({"taskid":1,"finished_tasks":[1]})");
    bus.publish("task_chain", nlohmann::json { { "chain", "Fight" }, { "state", "running" } });

    REQUIRE(broadcast.wait_for(2));
    REQUIRE(listened.wait_for(2));
    bus.request_stop_and_drain();

    const auto events = listened.snapshot();
    CHECK(events == broadcast.snapshot());
    REQUIRE(events.size() == 2);
    CHECK(events[0].second.at("action") == "extra");
    CHECK(events[1] == RecordedEvent { "task_chain", { { "chain", "Fight" }, { "state", "running" } } });
    const auto logged = stream.str();
    CHECK(logged.find("RoutingRestart") != std::string::npos);
    CHECK(logged.find("\"start\"") == std::string::npos);
    CHECK(logged.find("finished_tasks") == std::string::npos);
}

TEST_CASE("start 后 request_stop_and_drain 按序排空全部残余并干净停机")
{
    std::ostringstream stream;
    Collector broadcast;
    maaweb::webui::bus::EventBus bus { broadcast.sink(), memory_events_log(stream) };
    bus.start();

    for (int i = 0; i < 10; ++i) {
        bus.publish("heartbeat", nlohmann::json { { "ts", i } });
    }

    // 返回即 join 完成：停机感知 ≤100ms 空闲粒度 + ≤200ms 有界排空，取 10x 余量
    const auto begin = std::chrono::steady_clock::now();
    bus.request_stop_and_drain();
    const auto elapsed = std::chrono::steady_clock::now() - begin;
    CHECK(elapsed < std::chrono::seconds(3));

    std::vector<RecordedEvent> expected;
    for (int i = 0; i < 10; ++i) {
        expected.emplace_back("heartbeat", nlohmann::json { { "ts", i } });
    }
    CHECK(broadcast.snapshot() == expected);

    std::istringstream lines { stream.str() };
    std::size_t logged_count = 0;
    std::string line;
    while (std::getline(lines, line)) {
        ++logged_count;
        CHECK(nlohmann::json::parse(line) == nlohmann::json { { "type", "heartbeat" }, { "data", { { "ts", logged_count - 1 } } } });
    }
    CHECK(logged_count == 10);
}

TEST_CASE("停机排空预算约束积压队列，仅按序处理前缀")
{
    std::ostringstream stream;
    std::mutex mutex;
    std::vector<RecordedEvent> broadcasted;
    maaweb::webui::bus::EventBus bus {
        [&](const std::string& type, const nlohmann::json& payload) {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            std::lock_guard lock(mutex);
            broadcasted.emplace_back(type, payload);
        },
        memory_events_log(stream),
    };

    for (int i = 0; i < 30; ++i) {
        bus.publish("slow", nlohmann::json { { "seq", i } });
    }

    const auto begin = std::chrono::steady_clock::now();
    bus.start();
    bus.request_stop_and_drain();
    const auto elapsed = std::chrono::steady_clock::now() - begin;

    std::vector<RecordedEvent> recorded;
    {
        std::lock_guard lock(mutex);
        recorded = broadcasted;
    }
    // 30 * 20ms 的积压不能无限排空；预算内只处理有序前缀
    REQUIRE(!recorded.empty());
    CHECK(recorded.size() < 30);
    CHECK(elapsed < std::chrono::seconds(1));
    for (std::size_t i = 0; i < recorded.size(); ++i) {
        CHECK(recorded[i] == RecordedEvent { "slow", nlohmann::json { { "seq", static_cast<int>(i) } } });
    }

    std::istringstream lines { stream.str() };
    std::string line;
    std::size_t logged_count = 0;
    while (std::getline(lines, line)) {
        CHECK(nlohmann::json::parse(line) == nlohmann::json {
            { "type", "slow" }, { "data", { { "seq", static_cast<int>(logged_count) } } } });
        ++logged_count;
    }
    CHECK(logged_count == recorded.size());
}

TEST_CASE("normalizer 抛异常不终止 drain 线程，后续事件继续消费")
{
    std::ostringstream stream;
    Collector broadcast;
    Collector listened;
    maaweb::webui::bus::EventBus bus { broadcast.sink(), memory_events_log(stream),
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

    REQUIRE(broadcast.wait_for(1));
    REQUIRE(listened.wait_for(1));
    bus.request_stop_and_drain();
    const std::vector<RecordedEvent> expected { { "normalized", { { "ok", true } } } };
    CHECK(broadcast.snapshot() == expected);
    CHECK(listened.snapshot() == expected);
}

TEST_CASE("广播与落盘抛异常互不阻断，监听者仍收到每条已归一化事件")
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

    REQUIRE(broadcast.wait_for(2));
    REQUIRE(listened.wait_for(3));
    bus.request_stop_and_drain();
    CHECK(broadcast.snapshot()
        == std::vector<RecordedEvent> {
            { "bad_log", std::string("\xff", 1) },
            { "after_errors", { { "ok", true } } },
        });
    // 广播失败与落盘失败都各自隔离，事件仍按序通知监听者一次
    CHECK(listened.snapshot()
        == std::vector<RecordedEvent> {
            { "bad_broadcast", nlohmann::json::object() },
            { "bad_log", std::string("\xff", 1) },
            { "after_errors", { { "ok", true } } },
        });
    // 落盘失败不阻断后续事件落盘
    std::istringstream lines(stream.str());
    std::string line;
    REQUIRE(static_cast<bool>(std::getline(lines, line)));
    CHECK(nlohmann::json::parse(line) == nlohmann::json { { "type", "bad_broadcast" }, { "data", nlohmann::json::object() } });
    REQUIRE(static_cast<bool>(std::getline(lines, line)));
    CHECK(nlohmann::json::parse(line) == nlohmann::json { { "type", "after_errors" }, { "data", { { "ok", true } } } });
    CHECK_FALSE(std::getline(lines, line));
}
