#include "bus/event_bus.h"

#include <moodycamel/blockingconcurrentqueue.h>
#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#include <atomic>
#include <chrono>
#include <memory>
#include <thread>
#include <utility>

namespace maaweb::webui::bus {

namespace {

    // 归一化事件（001：Event{type, payload}，与 broadcast_event 接缝签名对齐）
    struct Event {
        std::string type;
        nlohmann::json payload;
    };

    // drain 线程空闲阻塞等待粒度 = 停机感知延迟上界
    constexpr std::int64_t kIdleTickUs = 100 * 1000;

    // 停机残余排空预算（Q5a：超时丢弃，不拖长停机）
    constexpr auto kDrainBudget = std::chrono::milliseconds(200);

} // namespace

struct EventBus::Impl {
    explicit Impl(http::HttpServer& http_server, std::shared_ptr<spdlog::logger> log)
        : http(http_server)
        , events_log(std::move(log))
    {
    }

    http::HttpServer& http;
    std::shared_ptr<spdlog::logger> events_log; // 可空：跳过落盘仅广播

    moodycamel::BlockingConcurrentQueue<Event> queue;
    std::thread drain_thread;
    std::atomic<bool> stop_requested { false };

    // 固定扇出（Q7a）：广播 + 结构化落盘
    void dispatch(const Event& event)
    {
        // 落点 1：WS 广播（帧序列化收敛于 http 层，Q9a）
        http.broadcast_event(event.type, event.payload);

        // 落点 2：一行 JSON，与 WS 外帧同构（001：结构化落盘）
        if (events_log) {
            events_log->info("{}",
                nlohmann::json { { "type", event.type }, { "data", event.payload } }.dump());
        }
    }

    // 停机残余有界排空：预算内尽力消费（写盘留痕），超时即弃
    void bounded_drain()
    {
        const auto deadline = std::chrono::steady_clock::now() + kDrainBudget;
        for (;;) {
            Event event;
            if (!queue.try_dequeue(event)) {
                // 队列空；与迟来生产者的竞态可接受（生产者由 daemon 先行停止）
                return;
            }
            dispatch(event);
            if (std::chrono::steady_clock::now() >= deadline) {
                return;
            }
        }
    }

    void run()
    {
        for (;;) {
            Event event;
            if (queue.try_dequeue(event)) {
                dispatch(event);
                continue;
            }
            if (stop_requested.load()) {
                break;
            }
            // 空闲阻塞消费（001：wait_dequeue_timed），停机位置起后最长 kIdleTick 内感知
            if (queue.wait_dequeue_timed(event, kIdleTickUs)) {
                dispatch(event);
            }
        }
        // 残余写盘留痕；广播侧 http 已停，落空无害（Q5a）
        bounded_drain();
    }
};

EventBus::EventBus(http::HttpServer& http, std::shared_ptr<spdlog::logger> events_log)
    : impl_(std::make_unique<Impl>(http, std::move(events_log)))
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
    Event event;
    if (!impl_->queue.try_dequeue(event)) {
        return false;
    }
    impl_->dispatch(event);
    return true;
}

} // namespace maaweb::webui::bus
