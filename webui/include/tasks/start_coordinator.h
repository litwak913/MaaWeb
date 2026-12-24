#pragma once

#include "core/maa_core_adapter.h"
#include "tasks/task_executor.h"

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include <nlohmann/json.hpp>

namespace maaweb::webui::config {
class ConfigStore;
}

namespace maaweb::webui::tasks {

class TaskRunTracker;

// 自动连接 + 启动的一次性编排结果（/api/start 未连接路径）。
enum class AutoStartError {
    None,
    NotConfigured, // 配置 connection 缺失/不完整
    InvalidTouchMode,
    InvalidExtras,
    SubmitFailed,
};

// 自动连接→启动协调器（M3.5）：/api/start 发现未连接时，用已保存 connection 配置
// 提交 core 异步连接（202 语义），等 async_call(Connect, ret) 经事件总线回传后，
// 在 runtime_mutex 内完成原队列启动；连接期间可被 /api/stop 取消（不启动任务，
// core 侧连接请求不可取消，可能稍后自然完成）。
//
// 线程模型：
// - begin/cancel_pending 由 HTTP 处理器持有 runtime_mutex 调用；
// - on_event 在 EventBus drain 线程调用，仅更新条件变量状态（不碰 core）；
// - worker 线程等待结果，再取 runtime_mutex 调用 core；始终先释放 state_mutex
//   再取 runtime_mutex（与 HTTP 的 runtime → state 顺序一致，无锁反转）。
class StartCoordinator {
public:
    using EventPublisher = std::function<void(const std::string&, const nlohmann::json&)>;

    StartCoordinator(config::ConfigStore& config_store,
        std::unique_ptr<core::MaaCoreAdapter>& core_adapter, TaskRunTracker& tracker,
        std::mutex& runtime_mutex);
    ~StartCoordinator();

    StartCoordinator(const StartCoordinator&) = delete;
    StartCoordinator& operator=(const StartCoordinator&) = delete;

    // 事件发布器（EventBus::publish）；须在 start()/API 可用前设置
    void set_event_publisher(EventPublisher publisher);

    void start();
    void stop();

    // 以下要求调用方已持有 runtime_mutex。
    // 校验已保存连接配置并提交异步连接；成功置 pending 并返回 None + call_id。
    AutoStartError begin(const nlohmann::json& normalized_queue, StartSelection selection,
        core::AsyncCallId& call_id);
    // 取消进行中的自动连接启动（不启动任务）；返回是否存在 pending
    bool cancel_pending();

    // 进行中的自动连接→启动（状态查询线程安全）
    bool pending() const;

    // EventBus 监听者入口（drain 线程；只更新状态机，不触碰 core）
    void on_event(const std::string& type, const nlohmann::json& payload);

private:
    struct ConnectResult {
        bool ok = false;
        std::string why;
    };

    struct Job {
        std::uint64_t generation = 0;
        core::AsyncCallId call_id = core::kInvalidAsyncCallId;
        nlohmann::json queue;
        StartSelection selection;
    };

    void worker_loop();
    void clear_pending_locked(std::uint64_t generation);
    void publish_failure(const char* phase, const std::string& code,
        const nlohmann::json& params, const std::string& why) const;

    config::ConfigStore& config_store_;
    std::unique_ptr<core::MaaCoreAdapter>& core_adapter_;
    TaskRunTracker& tracker_;
    std::mutex& runtime_mutex_;

    mutable std::mutex state_mutex_;
    std::condition_variable cv_;
    bool worker_started_ = false;
    bool stopping_ = false;
    bool pending_ = false;
    std::uint64_t generation_ = 0;
    core::AsyncCallId pending_call_id_ = core::kInvalidAsyncCallId;
    nlohmann::json pending_queue_;
    StartSelection pending_selection_;
    std::string pending_why_;
    std::map<core::AsyncCallId, ConnectResult> results_;
    std::deque<core::AsyncCallId> result_order_;
    EventPublisher publisher_;
    std::thread worker_;
};

} // namespace maaweb::webui::tasks
