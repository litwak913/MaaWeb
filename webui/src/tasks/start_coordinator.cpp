#include "tasks/start_coordinator.h"

#include "config/config_store.h"

#include <spdlog/spdlog.h>

#include <utility>

namespace maaweb::webui::tasks {

StartCoordinator::StartCoordinator(config::ConfigStore& config_store,
    std::unique_ptr<core::MaaCoreAdapter>& core_adapter, TaskRunTracker& tracker,
    std::mutex& runtime_mutex, InfrastPlanResolver infrast)
    : config_store_(config_store)
    , core_adapter_(core_adapter)
    , tracker_(tracker)
    , runtime_mutex_(runtime_mutex)
    , infrast_(std::move(infrast))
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
    }
    cv_.notify_one();
    if (worker_.joinable()) {
        worker_.join();
    }
}

ConnectSubmitError StartCoordinator::begin(const nlohmann::json& normalized_queue,
    StartSelection selection, core::AsyncCallId& call_id)
{
    call_id = core::kInvalidAsyncCallId;
    if (!core_adapter_) {
        return ConnectSubmitError::SubmitFailed;
    }
    const std::optional<ConnectRequest> request
        = saved_connect_request(config_store_.document());
    if (!request) {
        return ConnectSubmitError::NotConfigured;
    }
    nlohmann::json queue = normalized_queue;
    // core 回调只入队；同锁提交并登记 call_id，早到的结果由 drain 线程在解锁后处理。
    std::lock_guard lock(state_mutex_);
    const ConnectSubmitError submit_error
        = submit_connect_request(*core_adapter_, *request, call_id);
    if (submit_error != ConnectSubmitError::None) {
        return submit_error;
    }
    ++generation_;
    pending_ = true;
    pending_call_id_ = call_id;
    // worker 取走 queue 后，状态查询和启动失败事件仍需要工具类型。
    pending_tool_type_ = selection.tool ? queue.at(0).at("type").get<std::string>() : "";
    pending_queue_ = std::move(queue);
    pending_selection_ = std::move(selection);
    pending_why_.clear();
    pending_result_.reset();
    return ConnectSubmitError::None;
}

bool StartCoordinator::cancel_pending()
{
    std::lock_guard lock(state_mutex_);
    if (!pending_) {
        return false;
    }
    pending_ = false;
    pending_selection_ = { };
    pending_queue_.clear();
    ++generation_;
    return true;
}

bool StartCoordinator::pending() const
{
    std::lock_guard lock(state_mutex_);
    return pending_;
}

std::string StartCoordinator::pending_tool_type() const
{
    std::lock_guard lock(state_mutex_);
    return pending_ ? pending_tool_type_ : "";
}

void StartCoordinator::clear_pending(std::uint64_t generation)
{
    std::lock_guard lock(state_mutex_);
    if (pending_ && generation_ == generation) {
        pending_ = false;
        ++generation_;
    }
}

void StartCoordinator::publish_failure(const char* phase, const char* code,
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
    if (auto tool = pending_tool_type(); !tool.empty()) {
        data["run_source"] = "tool";
        data["tool_type"] = std::move(tool);
    }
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
    {
        std::lock_guard lock(state_mutex_);
        if (!pending_ || *id_it != pending_call_id_) {
            return;
        }
        pending_result_ = ok;
    }
    cv_.notify_one();
}

void StartCoordinator::worker_loop()
{
    for (;;) {
        Job job;
        bool connected;
        std::string why;
        {
            std::unique_lock lock(state_mutex_);
            cv_.wait(lock, [&] { return stopping_ || (pending_ && pending_result_.has_value()); });
            if (stopping_) {
                return;
            }
            connected = pending_result_.value_or(false);
            why = std::move(pending_why_);
            job.generation = generation_;
            job.call_id = pending_call_id_;
            job.queue = std::move(pending_queue_);
            job.selection = std::move(pending_selection_);
        }

        std::lock_guard runtime_lock(runtime_mutex_);
        {
            std::lock_guard lock(state_mutex_);
            if (!pending_ || generation_ != job.generation) {
                continue; // 已被 /api/stop 取消
            }
        }
        if (!connected) {
            spdlog::warn("自动连接失败，任务未启动: call_id={} why={}", job.call_id,
                why.empty() ? "(无原因)" : why);
            publish_failure("connect", "connect_failed", nlohmann::json::object(), why);
            clear_pending(job.generation);
            continue;
        }
        if (!core_adapter_) {
            publish_failure("start", "core_not_ready", nlohmann::json::object(), { });
            clear_pending(job.generation);
            continue;
        }
        const auto doc = config_store_.document();
        const tasks::TaskContext context { config::doc_client_type(doc),
            config::doc_is_pc_connection(doc) };
        const auto result = start_task_queue(
            *core_adapter_, job.queue, tracker_, job.selection, context, infrast_);
        if (!result.ok()) {
            const auto code = start_queue_error_code(result.error);
            spdlog::warn("自动连接成功但任务队列启动失败: code={} index={} type={}", code,
                result.index, result.type);
            publish_failure("start", code, result.error_params(), { });
        }
        clear_pending(job.generation);
    }
}

} // namespace maaweb::webui::tasks
