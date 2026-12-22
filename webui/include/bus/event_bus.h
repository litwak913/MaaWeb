#pragma once

#include "bus/event_normalizer.h"

#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace spdlog {
class logger;
}

namespace maaweb::webui::bus {

// 事件总线（001 事件流）：生产者无锁入队（规则 3：回调线程零阻塞），
// drain 线程归一化消费，经注入的广播 sink / 落盘 logger / 监听者扇出。
// 总线不感知 http、tasks 等上层模块——WS 广播由组合根以 sink 接入，
// M3 状态机等消费者以 add_listener 订阅归一化事件（非阻塞）。
class EventBus {
public:
    // 归一化事件的通用消费签名（类型 + 已解析 payload）。
    using EventSink = std::function<void(const std::string& type, const nlohmann::json& payload)>;
    using Listener = EventSink;

    // broadcast 可为空（测试 / 无 WS 路径跳过广播）；events_log 可为空
    // （目录创建失败等），此时跳过落盘仅广播；normalizer 由组合根注入
    // （core raw → EventNormalizer + TaskRunTracker），为空时 raw 事件被忽略。
    explicit EventBus(EventSink broadcast, std::shared_ptr<spdlog::logger> events_log,
        RawNormalizer normalizer = { });
    ~EventBus();

    EventBus(const EventBus&) = delete;
    EventBus& operator=(const EventBus&) = delete;

    // 生产者侧：任意线程可调（含将来的 MaaCore 回调线程），无锁入队立即返回，
    // 不做任何扇出工作（规则 3：回调内只投递）。
    void publish(const std::string& type, const nlohmann::json& payload);

    // 生产者侧（MaaCore 回调线程，M2/M3）：拷贝 details 后无锁入队立即返回
    // （规则 3：零阻塞、零解析）。drain 线程经注入的 RawNormalizer 归一化：
    // 成功事件扇出；Filtered 丢弃；Unmapped / Invalid 仅落盘留痕。
    void publish_raw(AsstMsgId msg, std::string_view details_json);

    // 订阅归一化事件（drain 线程回调，实现须非阻塞；须在 start() 前注册）。
    // 仅收到成功归一化的事件；未映射/非法 JSON/过滤事件不通知。
    void add_listener(Listener listener);

    // 起 drain 线程。重复调用不做保护，生命周期由 daemon 控制（同 HttpServer 约定）。
    void start();

    // 停机（Q5a）：置停机位 → join。drain 线程内有界排空残余（≤200ms，写盘留痕；
    // 此时广播侧可能已停，落空无害）。未 start 过则同步有界排空（测试路径）。
    void request_stop_and_drain();

    // 测试缝：同步消费至多一条事件（正常路径由 drain 线程驱动），返回是否消费到。
    bool drain_once();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace maaweb::webui::bus
