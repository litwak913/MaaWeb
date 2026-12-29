#include "bus/event_bus.h"

#include <moodycamel/blockingconcurrentqueue.h>
#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#include <atomic>
#include <chrono>
#include <exception>
#include <memory>
#include <thread>
#include <utility>
#include <variant>

namespace maaweb::webui::bus {

namespace {

    // drain 线程空闲阻塞等待粒度 = 停机感知延迟上界
    constexpr std::int64_t kIdleTickUs = 100 * 1000;

    // 停机残余排空预算（Q5a：超时丢弃，不拖长停机）
    constexpr auto kDrainBudget = std::chrono::milliseconds(200);

} // namespace

struct EventBus::Impl {
    Impl(EventSink broadcast_sink, std::shared_ptr<spdlog::logger> log,
        RawNormalizer raw_normalizer)
        : broadcast(std::move(broadcast_sink))
        , events_log(std::move(log))
        , normalizer(std::move(raw_normalizer))
    {
    }

    EventSink broadcast; // 可空：跳过广播
    std::shared_ptr<spdlog::logger> events_log; // 可空：跳过落盘仅广播
    RawNormalizer normalizer; // 可空：raw 事件忽略
    std::vector<Listener> listeners; // start() 前注册，drain 线程顺序调用

    // publish（归一化）与 publish_raw（待归一化）共用一队列，保序
    using QueueItem = std::variant<Event, RawEvent>;
    moodycamel::BlockingConcurrentQueue<QueueItem> queue;
    std::thread drain_thread;
    std::atomic<bool> stop_requested { false };

    // 固定扇出（Q7a）：广播 + 结构化落盘 + 监听者；sink 由组合根注入，
    // 总线本身不依赖 http 模块。
    void dispatch(const Event& event)
    {
        // 落点 1：WS 广播（帧序列化收敛于 http 层，Q9a）
        if (broadcast) {
            broadcast(event.type, event.payload);
        }

        // 落点 2：一行 JSON，与 WS 外帧同构（001：结构化落盘）
        if (events_log) {
            events_log->info("{}",
                nlohmann::json { { "type", event.type }, { "data", event.payload } }.dump());
        }

        // 落点 3：运行时监听者（M3 状态机等；非阻塞约定）
        for (const auto& listener : listeners) {
            if (!listener) {
                continue;
            }
            try {
                listener(event.type, event.payload);
            } catch (const std::exception& e) {
                spdlog::error("事件监听者处理异常（type={}）: {}", event.type, e.what());
            } catch (...) {
                spdlog::error("事件监听者处理未知异常（type={}）", event.type);
            }
        }
    }

    // raw 归一化（drain 线程内）：经注入 normalizer 转换；未映射 / 解析失败
    // 仅落盘留痕不广播；有意过滤（高频噪声）不落盘不广播
    void dispatch_raw(const RawEvent& raw)
    {
        if (!normalizer) {
            return;
        }
        const NormalizeOutput output = normalizer(raw);
        switch (output.kind) {
        case NormalizeKind::Event:
            dispatch(output.event);
            return;
        case NormalizeKind::Filtered:
            return;
        case NormalizeKind::Unmapped:
            if (events_log) {
                events_log->info("{}",
                    nlohmann::json {
                        { "type", "unmapped" },
                        { "data",
                            { { "msg", raw.msg },
                                { "name",
                                    std::string(core::asst_msg_name(
                                        static_cast<core::AsstMsg>(raw.msg))) },
                                { "details", raw.details } } },
                    }
                        .dump());
            }
            return;
        case NormalizeKind::Invalid:
            if (events_log) {
                events_log->info("{}",
                    nlohmann::json {
                        { "type", "invalid" },
                        { "data", { { "msg", raw.msg }, { "details", raw.details } } },
                    }
                        .dump());
            }
            return;
        }
    }

    void process(const QueueItem& item)
    {
        try {
            if (const auto* event = std::get_if<Event>(&item)) {
                dispatch(*event);
            } else if (const auto* raw = std::get_if<RawEvent>(&item)) {
                dispatch_raw(*raw);
            }
        } catch (const std::exception& e) {
            spdlog::error("事件总线消费事件异常: {}", e.what());
        } catch (...) {
            spdlog::error("事件总线消费事件未知异常");
        }
    }

    // 停机残余有界排空：预算内尽力消费（写盘留痕），超时即弃
    void bounded_drain()
    {
        const auto deadline = std::chrono::steady_clock::now() + kDrainBudget;
        for (;;) {
            QueueItem item;
            if (!queue.try_dequeue(item)) {
                // 队列空；与迟来生产者的竞态可接受（生产者由 daemon 先行停止）
                return;
            }
            process(item);
            if (std::chrono::steady_clock::now() >= deadline) {
                spdlog::debug("停机排空预算已耗尽，残余事件被丢弃");
                return;
            }
        }
    }

    void run()
    {
        for (;;) {
            QueueItem item;
            if (queue.try_dequeue(item)) {
                process(item);
                continue;
            }
            if (stop_requested.load()) {
                break;
            }
            // 空闲阻塞消费（001：wait_dequeue_timed），停机位置起后最长 kIdleTick 内感知
            if (queue.wait_dequeue_timed(item, kIdleTickUs)) {
                process(item);
            }
        }
        // 残余写盘留痕；广播侧 http 已停，落空无害（Q5a）
        bounded_drain();
    }
};

EventBus::EventBus(
    EventSink broadcast, std::shared_ptr<spdlog::logger> events_log, RawNormalizer normalizer)
    : impl_(std::make_unique<Impl>(
          std::move(broadcast), std::move(events_log), std::move(normalizer)))
{
}

EventBus::~EventBus()
{
    request_stop_and_drain();
}

void EventBus::publish(const std::string& type, const nlohmann::json& payload)
{
    // 仅无锁入队，立即返回（规则 3）
    impl_->queue.enqueue(Event { type, payload });
}

void EventBus::publish_raw(AsstMsgId msg, std::string_view details_json)
{
    // 回调线程侧只做拷贝 + 无锁入队（规则 3：零阻塞、零解析）
    impl_->queue.enqueue(RawEvent { msg, std::string(details_json) });
}

void EventBus::add_listener(Listener listener)
{
    impl_->listeners.push_back(std::move(listener));
}

void EventBus::start()
{
    impl_->drain_thread = std::thread([this] { impl_->run(); });
    spdlog::debug("事件总线 drain 线程已启动");
}

void EventBus::request_stop_and_drain()
{
    impl_->stop_requested.store(true);
    if (impl_->drain_thread.joinable()) {
        impl_->drain_thread.join(); // 线程自带有界排空后退出
        spdlog::debug("事件总线 drain 线程已停止");
    } else {
        impl_->bounded_drain(); // 未 start（测试 / 装配失败路径）：同步排空
    }
}

bool EventBus::drain_once()
{
    Impl::QueueItem item;
    if (!impl_->queue.try_dequeue(item)) {
        return false;
    }
    impl_->process(item);
    return true;
}

} // namespace maaweb::webui::bus
