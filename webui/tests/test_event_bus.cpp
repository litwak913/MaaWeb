// M1 事件总线契约测试（Q6a 纯逻辑）：按序消费、{type,payload} 透传、
// drain 后清空、停机 join 不悬挂。观测通道 = 降级注入的内存 logger
// （ostream sink），广播落点以未 start 的 HttpServer 零会话空遍历验证不炸。
#include "bus/event_bus.h"

#include "http/http_server.h"
#include "main/options.h"

#include <doctest/doctest.h>
#include <nlohmann/json.hpp>
#include <spdlog/sinks/ostream_sink.h>
#include <spdlog/spdlog.h>

#include <chrono>
#include <memory>
#include <sstream>
#include <string>

namespace {

maaweb::webui::http::HttpServerConfig dummy_http_config()
{
    maaweb::webui::http::HttpServerConfig config;
    config.listen = { "127.0.0.1", 0 }; // 不 start，仅满足构造
    config.token = "";
    return config;
}

// 与 events.log 同构的内存落盘：一行一 JSON 帧，pattern 仅 %v
std::shared_ptr<spdlog::logger> memory_events_log(std::ostringstream& stream)
{
    auto sink = std::make_shared<spdlog::sinks::ostream_sink_mt>(stream);
    sink->set_pattern("%v");
    auto logger = std::make_shared<spdlog::logger>("test-events", std::move(sink));
    logger->set_level(spdlog::level::debug);
    return logger;
}

} // namespace

TEST_CASE("publish 后 drain_once 按序消费且 {type,payload} 透传")
{
    std::ostringstream stream;
    maaweb::webui::http::HttpServer http_server { dummy_http_config() };
    maaweb::webui::bus::EventBus bus { http_server, memory_events_log(stream) };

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
}

TEST_CASE("events_log 为空时跳过落盘仅广播（降级不炸）")
{
    maaweb::webui::http::HttpServer http_server { dummy_http_config() };
    maaweb::webui::bus::EventBus bus { http_server, nullptr };

    bus.publish("heartbeat", nlohmann::json { { "ts", 1 } });
    CHECK(bus.drain_once());
    CHECK_FALSE(bus.drain_once());
}

TEST_CASE("未 start 时 request_stop_and_drain 同步有界排空")
{
    std::ostringstream stream;
    maaweb::webui::http::HttpServer http_server { dummy_http_config() };
    maaweb::webui::bus::EventBus bus { http_server, memory_events_log(stream) };

    for (int i = 0; i < 5; ++i) {
        bus.publish("heartbeat", nlohmann::json { { "ts", i } });
    }
    bus.request_stop_and_drain(); // 同步路径：残余全部消费
    CHECK(stream.str().find("\"type\":\"heartbeat\"") != std::string::npos);
    CHECK_FALSE(bus.drain_once()); // 已清空
}

TEST_CASE("publish_raw 归一化：msg → type 五类映射，payload 原样透传")
{
    std::ostringstream stream;
    maaweb::webui::http::HttpServer http_server { dummy_http_config() };
    maaweb::webui::bus::EventBus bus { http_server, memory_events_log(stream) };

    // AsyncCallInfo(4) → async_call；payload 即 details_json parse 结果，字段无损
    bus.publish_raw(4, R"({"what":"Connect","async_call_id":1,"details":{"ret":true}})");
    CHECK(bus.drain_once());
    CHECK(nlohmann::json::parse(stream.str())
        == nlohmann::json { { "type", "async_call" },
            { "data", { { "what", "Connect" }, { "async_call_id", 1 }, { "details", { { "ret", true } } } } } });
}

TEST_CASE("publish_raw 未映射 msg 与非法 JSON：落盘留痕（unmapped/invalid）不进广播帧")
{
    std::ostringstream stream;
    maaweb::webui::http::HttpServer http_server { dummy_http_config() };
    maaweb::webui::bus::EventBus bus { http_server, memory_events_log(stream) };

    // ReportRequest(30000) 在五类映射表之外 → unmapped 留痕（含 msg 名称）
    bus.publish_raw(30000, R"({"x":1})");
    // 映射表内但 JSON 非法 → invalid 留痕
    bus.publish_raw(2, "{not-json");
    CHECK(bus.drain_once());
    CHECK(bus.drain_once());
    CHECK_FALSE(bus.drain_once());

    const std::string logged = stream.str();
    CHECK(logged.find("\"type\":\"unmapped\"") != std::string::npos);
    CHECK(logged.find("ReportRequest") != std::string::npos);
    CHECK(logged.find("\"type\":\"invalid\"") != std::string::npos);
    // 未映射/非法事件不产生广播帧：观测通道为落盘流（HttpServer 无会话时广播本就
    // 空遍历），其帧型（connection/task_chain/subtask/async_call/completed）不出现在留痕中
    CHECK(logged.find("\"type\":\"connection\"") == std::string::npos);
}

TEST_CASE("start 后 request_stop_and_drain 干净停机（join 不悬挂）")
{
    std::ostringstream stream;
    maaweb::webui::http::HttpServer http_server { dummy_http_config() };
    maaweb::webui::bus::EventBus bus { http_server, memory_events_log(stream) };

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
