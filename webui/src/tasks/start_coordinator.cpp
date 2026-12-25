#include "tasks/start_coordinator.h"

#include "config/config_store.h"
#include "tasks/connect_request.h"
#include "tasks/task_registry.h"
#include "tasks/task_run_tracker.h"

#include <spdlog/spdlog.h>

#include <utility>

namespace maaweb::webui::tasks {

StartCoordinator::StartCoordinator(config::ConfigStore& config_store,
    std::unique_ptr<core::MaaCoreAdapter>& core_adapter, TaskRunTracker& tracker,
    std::mutex& runtime_mutex)
    : config_store_(config_store)
    , core_adapter_(core_adapter)
    , tracker_(tracker)
    , runtime_mutex_(runtime_mutex)
{
}

StartCoordinator::~StartCoordinator()
{
    stop();
}

void StartCoordinator::set_event_publisher(EventPublisher publisher)
{
    std::lock_guard lock(state_mutex_);
    publisher_ = std::move(publisher);
}

void StartCoordinator::start()
{
    std::lock_guard lock(state_mutex_);
    if (worker_started_) {
        return;
    }
    worker_started_ = true;
    worker_ = std::thread([this] { worker_loop(); });
}

void StartCoordinator::stop()
{
    {
        std::lock_guard lock(state_mutex_);
        stopping_ = true;
        if (pending_) {
            pending_ = false;
            ++generation_;
        }
        cv_.notify_all();
    }
    if (worker_.joinable()) {
        worker_.join();
    }
}

AutoStartError StartCoordinator::begin(const nlohmann::json& normalized_queue,
    StartSelection selection, core::AsyncCallId& call_id)
{
    call_id = core::kInvalidAsyncCallId;
    if (!core_adapter_) {
        return AutoStartError::SubmitFailed;
    }
    const std::optional<ConnectRequest> request
        = saved_connect_request(config_store_.document());
    if (!request) {
        spdlog::warn("自动连接失败：配置 connection 缺失或不完整");
        return AutoStartError::NotConfigured;
    }
    const ConnectSubmitError submit_error
        = submit_connect_request(*core_adapter_, *request, call_id);
    switch (submit_error) {
    case ConnectSubmitError::None:
        break;
    case ConnectSubmitError::InvalidTouchMode:
        return AutoStartError::InvalidTouchMode;
    case ConnectSubmitError::InvalidExtras:
        return AutoStartError::InvalidExtras;
    case ConnectSubmitError::SubmitFailed:
        return AutoStartError::SubmitFailed;
    }
    {
        std::lock_guard lock(state_mutex_);
        ++generation_;
        pending_ = true;
        pending_call_id_ = call_id;
        pending_queue_ = normalized_queue;
        pending_selection_ = selection;
        pending_why_.clear();
        cv_.notify_all();
    }
    return AutoStartError::None;
}

bool StartCoordinator::cancel_pending()
{
    std::lock_guard lock(state_mutex_);
    if (!pending_) {
        return false;
    }
    pending_ = false;
    ++generation_;
    cv_.notify_all();
    return true;
}

bool StartCoordinator::pending() const
{
    std::lock_guard lock(state_mutex_);
    return pending_;
}

void StartCoordinator::clear_pending_locked(std::uint64_t generation)
{
    std::lock_guard lock(state_mutex_);
    if (pending_ && generation_ == generation) {
        pending_ = false;
        ++generation_;
    }
    cv_.notify_all();
}

void StartCoordinator::publish_failure(const char* phase, const std::string& code,
    const nlohmann::json& params, const std::string& why) const
{
    EventPublisher publisher;
    {
        std::lock_guard lock(state_mutex_);
        publisher = publisher_;
    }
    if (!publisher) {
        return;
    }
    nlohmann::json data = {
        { "phase", phase },
        { "code", code },
    };
    if (!params.is_null() && !params.empty()) {
        data["params"] = params;
    }
    if (!why.empty()) {
        data["why"] = why;
    }
    publisher("start_failed", data);
}

void StartCoordinator::on_event(const std::string& type, const nlohmann::json& payload)
{
    if (!payload.is_object()) {
        return;
    }
    if (type == "connection") {
        const auto why_it = payload.find("why");
        if (why_it != payload.end() && why_it->is_string() && !why_it->get_ref<const std::string&>().empty()) {
            std::lock_guard lock(state_mutex_);
            if (pending_) {
                pending_why_ = why_it->get<std::string>();
            }
        }
        return;
    }
    if (type != "async_call") {
        return;
    }
    if (payload.value("what", std::string { }) != "Connect") {
        return;
    }
    const auto id_it = payload.find("async_call_id");
    if (id_it == payload.end() || !id_it->is_number_integer()) {
        return;
    }
    const auto details_it = payload.find("details");
    bool ok = false;
    if (details_it != payload.end() && details_it->is_object()) {
        const auto ret_it = details_it->find("ret");
        ok = ret_it != details_it->end() && ret_it->is_boolean() && ret_it->get<bool>();
    }
    const core::AsyncCallId call_id
        = static_cast<core::AsyncCallId>(id_it->get<std::int64_t>());
    {
        std::lock_guard lock(state_mutex_);
        results_[call_id] = ConnectResult { ok, { } };
        result_order_.push_back(call_id);
        while (result_order_.size() > 8) {
            results_.erase(result_order_.front());
            result_order_.pop_front();
        }
        cv_.notify_all();
    }
}

void StartCoordinator::worker_loop()
{
    for (;;) {
        Job job;
        ConnectResult result;
        {
            std::unique_lock lock(state_mutex_);
            cv_.wait(lock, [&] {
                if (stopping_) {
                    return true;
                }
                return pending_ && results_.find(pending_call_id_) != results_.end();
            });
            if (stopping_) {
                return;
            }
            const auto it = results_.find(pending_call_id_);
            if (it == results_.end()) {
                continue;
            }
            result = it->second;
            if (result.why.empty()) {
                result.why = pending_why_;
            }
            job.generation = generation_;
            job.call_id = pending_call_id_;
            job.queue = pending_queue_;
            job.selection = pending_selection_;
            results_.erase(it);
        }

        std::lock_guard runtime_lock(runtime_mutex_);
        {
            std::lock_guard lock(state_mutex_);
            if (!pending_ || generation_ != job.generation) {
                continue; // 已被 /api/stop 取消
            }
        }
        if (!result.ok) {
            spdlog::warn("自动连接失败，任务未启动: call_id={} why={}", job.call_id,
                result.why.empty() ? "(无原因)" : result.why);
            publish_failure("connect", "connect_failed", nlohmann::json::object(), result.why);
            clear_pending_locked(job.generation);
            continue;
        }
        if (!core_adapter_) {
            publish_failure("start", "core_not_ready", nlohmann::json::object(), { });
            clear_pending_locked(job.generation);
            continue;
        }
        const std::string client_type
            = config::doc_client_type(config_store_.document());
        const StartQueueResult start_result = start_task_queue(
            *core_adapter_, job.queue, &tracker_, job.selection, client_type);
        if (start_result.ok()) {
            std::string ids;
            for (const AppendedTask& task : start_result.tasks) {
                if (!ids.empty()) {
                    ids += ", ";
                }
                ids += task.type + "#" + std::to_string(task.task_id);
            }
            spdlog::info("自动连接成功，任务队列已启动: 启用 {} 条 [{}]", start_result.appended,
                ids);
            clear_pending_locked(job.generation);
            continue;
        }
        std::string code;
        nlohmann::json params = nlohmann::json::object();
        switch (start_result.error) {
        case StartQueueError::TaskRunning:
            code = "task_running";
            break;
        case StartQueueError::NotConnected:
            code = "not_connected";
            break;
        case StartQueueError::NoEnabledTasks:
            code = "no_enabled_tasks";
            break;
        case StartQueueError::AppendFailed:
            code = "task_append_failed";
            params = { { "index", start_result.index }, { "type", start_result.type } };
            break;
        case StartQueueError::StartFailed:
            code = "start_failed";
            break;
        case StartQueueError::IndexOutOfRange:
            code = "task_not_found";
            params = { { "index", start_result.index } };
            break;
        case StartQueueError::None:
            break;
        }
        spdlog::warn("自动连接成功但任务队列启动失败: code={} index={} type={}", code,
            start_result.index, start_result.type);
        publish_failure("start", code, params, { });
        clear_pending_locked(job.generation);
    }
}

} // namespace maaweb::webui::tasks
