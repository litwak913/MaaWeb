#pragma once

#include "bus/event.h"

#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace spdlog {
class logger;
}

namespace maaweb::webui::bus {

// 事件总线：生产者无锁入队（规则 3：回调线程零阻塞），
// drain 线程归一化消费，经注入的广播 sink / 落盘 logger / 监听者扇出。
// 总线不感知 http、tasks 等上层模块——WS 广播由组合根以 sink 接入，
// 状态机等消费者以 add_listener 订阅归一化事件（非阻塞）。
class EventBus {
public:
    // 归一化事件的通用消费签名（类型 + 已解析 payload）。
    using EventSink = std::function<void(const std::string& type, const nlohmann::json& payload)>;
    using Listener = EventSink;

    // broadcast 为广播 sink（由组合根注入）；events_log 可为空
    // （目录创建失败等），此时跳过落盘仅广播；normalizer 由组合根注入，
    // 为空时 raw 事件被忽略。
    explicit EventBus(EventSink broadcast, std::shared_ptr<spdlog::logger> events_log,
        RawNormalizer normalizer = { });
    ~EventBus();

    EventBus(const EventBus&) = delete;
    EventBus& operator=(const EventBus&) = delete;

    // 生产者侧：任意线程可调，无锁入队立即返回，
    // 不做任何扇出工作（规则 3：回调内只投递）。
    void publish(const std::string& type, const nlohmann::json& payload);

    // 生产者侧（MaaCore 回调线程）：拷贝 details 后无锁入队立即返回
    // （规则 3：零阻塞、零解析）。drain 线程经注入的 RawNormalizer 归一化：
    // 普通事件扇出；Internal 仅通知监听者并记摘要；Filtered 丢弃；Unmapped / Invalid 仅落盘留痕。
    void publish_raw(AsstMsgId msg, std::string_view details_json);

    // 订阅归一化事件（drain 线程回调，实现须非阻塞；须在 start() 前注册）。
    // 仅收到成功归一化的事件；未映射/非法 JSON/过滤事件不通知。
    void add_listener(Listener listener);

    // 起 drain 线程。重复调用不做保护，生命周期由 daemon 控制（同 HttpServer 约定）。
    void start();

    // 请求停机并等待 drain 线程退出。线程在取件之间检查停机位，空闲时每次最多等 100 ms。
    // 观察到停机后开始计时，按序处理积压事件，200 ms 到期后丢弃余项。
    // 只在处理下一项前检查预算，已开始的处理不中断，join 可能超过 200 ms。
    // 未 start 或已停止时重复调用直接返回。
    void request_stop_and_drain();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace maaweb::webui::bus
