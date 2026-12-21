#pragma once

#include "core/asst_msg.h"
#include "http/http_server.h"

#include <memory>
#include <string>
#include <string_view>

#include <nlohmann/json_fwd.hpp>

namespace spdlog {
class logger;
}

namespace maaweb::webui::bus {

// 事件总线（001 事件流）：生产者无锁入队（规则 3：回调线程零阻塞），
// drain 线程归一化消费，固定扇出（Q7a）——WS 广播直连 HttpServer、
// 结构化落盘直连 events logger（001：debug/events.log）。
// 扇出为硬编码落点，M3 任务状态机加入时在 drain 循环内扩一行。
class EventBus {
public:
    // events_log 可为空（目录创建失败等），此时跳过落盘仅广播。
    explicit EventBus(http::HttpServer& http, std::shared_ptr<spdlog::logger> events_log);
    ~EventBus();

    EventBus(const EventBus&) = delete;
    EventBus& operator=(const EventBus&) = delete;

    // 生产者侧：任意线程可调（含将来的 MaaCore 回调线程），无锁入队立即返回，
    // 不做任何扇出工作（规则 3：回调内只投递）。
    void publish(const std::string& type, const nlohmann::json& payload);

    // 生产者侧（MaaCore 回调线程，M2）：拷贝 details 后无锁入队立即返回（规则 3：
    // 零阻塞、零解析）。drain 线程归一化：AsstMsgId → WS type（001 事件流五类
    // 映射）+ JSON parse，payload 原样透传；映射表外 / 解析失败 → 仅落盘
    // 留痕（unmapped/invalid），不广播（M2 轮 Q9a 裁决）。
    void publish_raw(AsstMsgId msg, std::string_view details_json);

    // 起 drain 线程。重复调用不做保护，生命周期由 daemon 控制（同 HttpServer 约定）。
    void start();

    // 停机（Q5a）：置停机位 → join。drain 线程内有界排空残余（≤200ms，写盘留痕；
    // 此时 http 已停，广播自然落空）。未 start 过则同步有界排空（测试路径）。
    void request_stop_and_drain();

    // 测试缝：同步消费至多一条事件（正常路径由 drain 线程驱动），返回是否消费到。
    bool drain_once();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace maaweb::webui::bus
