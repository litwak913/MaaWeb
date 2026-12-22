#include "bus/event_bus.h"

#include <moodycamel/blockingconcurrentqueue.h>
#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#include <atomic>
#include <chrono>
#include <memory>
#include <thread>
#include <utility>
#include <variant>

namespace maaweb::webui::bus {

namespace {

    // 归一化事件（001：Event{type, payload}，与 broadcast_event 接缝签名对齐）
    struct Event {
        std::string type;
        nlohmann::json payload;
    };

    // 待归一化 raw（publish_raw 入队形态；drain 线程转换为 Event 或落盘留痕）
    struct RawEvent {
        AsstMsgId msg;
        std::string details;
    };

    // AsstMsgId → WS type 映射（001 事件流五类；映射表外 → 空 = 不广播仅落盘）
    std::string_view map_msg_to_type(AsstMsgId msg)
    {
        using M = core::AsstMsg;
        switch (static_cast<M>(msg)) {
        case M::ConnectionInfo:
            return "connection";
        case M::TaskChainError:
        case M::TaskChainStart:
        case M::TaskChainCompleted:
        case M::TaskChainExtraInfo:
        case M::TaskChainStopped:
            return "task_chain";
        case M::SubTaskError:
        case M::SubTaskStart:
        case M::SubTaskCompleted:
        case M::SubTaskExtraInfo:
        case M::SubTaskStopped:
            return "subtask";
        case M::AsyncCallInfo:
            return "async_call";
        case M::AllTasksCompleted:
            return "completed";
        default:
            return { };
        }
    }

    // drain 线程空闲阻塞等待粒度 = 停机感知延迟上界
    constexpr std::int64_t kIdleTickUs = 100 * 1000;

    // 停机残余排空预算（Q5a：超时丢弃，不拖长停机）
    constexpr auto kDrainBudget = std::chrono::milliseconds(200);

} // namespace

struct EventBus::Impl {
    Impl(EventSink broadcast_sink, std::shared_ptr<spdlog::logger> log)
        : broadcast(std::move(broadcast_sink))
        , events_log(std::move(log))
    {
    }

    EventSink broadcast; // 可空：跳过广播
    std::shared_ptr<spdlog::logger> events_log; // 可空：跳过落盘仅广播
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
            if (listener) {
                listener(event.type, event.payload);
            }
        }
    }

    // raw 归一化（drain 线程内）：映射 + parse；未映射 / 解析失败 → 落盘留痕不广播
    void dispatch_raw(const RawEvent& raw)
    {
        const std::string_view type = map_msg_to_type(raw.msg);
        if (type.empty()) {
            // 未映射 msg（ReportRequest / InternalError / …，M2 Q9a）：events.log 留痕
            if (events_log) {
                events_log->info("{}",
                    nlohmann::json {
                        { "type", "unmapped" },
                        { "data",
                            { { "msg", raw.msg },
                                { "name", std::string(core::asst_msg_name(static_cast<core::AsstMsg>(raw.msg))) },
                                { "details", raw.details } } },
                    }
                        .dump());
            }
            return;
        }
        const nlohmann::json payload
            = nlohmann::json::parse(raw.details, nullptr, /*allow_exceptions=*/false);
        if (payload.is_discarded()) {
            // 非法 JSON：落盘留痕不广播（防坏帧进 WS）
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
        dispatch(Event { std::string(type), payload });
    }

    void process(const QueueItem& item)
    {
        if (const auto* event = std::get_if<Event>(&item)) {
            dispatch(*event);
        } else if (const auto* raw = std::get_if<RawEvent>(&item)) {
            dispatch_raw(*raw);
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

EventBus::EventBus(EventSink broadcast, std::shared_ptr<spdlog::logger> events_log)
    : impl_(std::make_unique<Impl>(std::move(broadcast), std::move(events_log)))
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
}

void EventBus::request_stop_and_drain()
{
    impl_->stop_requested.store(true);
    if (impl_->drain_thread.joinable()) {
        impl_->drain_thread.join(); // 线程自带有界排空后退出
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
