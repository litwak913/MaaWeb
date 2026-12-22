#include "tasks/task_run_tracker.h"

#include "bus/event_normalizer.h"

#include <nlohmann/json.hpp>

#include <algorithm>

namespace maaweb::webui::tasks {

namespace {

    std::int64_t int_or_zero(const nlohmann::json& object, const char* key)
    {
        if (!object.is_object()) {
            return 0;
        }
        const auto it = object.find(key);
        if (it == object.end() || !it->is_number_integer()) {
            return 0;
        }
        return it->get<std::int64_t>();
    }

    std::string status_for_action(const std::string& action)
    {
        if (action == "completed") {
            return "completed";
        }
        if (action == "error") {
            return "error";
        }
        if (action == "stopped") {
            return "stopped";
        }
        return "running";
    }

} // namespace

void TaskRunTracker::observe(bus::Event& event)
{
    if (!event.payload.is_object()) {
        return;
    }
    std::lock_guard lock(mutex_);
    if (event.type == "task_chain") {
        observe_task_chain(event.payload);
    } else if (event.type == "completed") {
        observe_completed(event.payload);
    }
}

void TaskRunTracker::register_active_tasks(std::vector<ActiveTaskInfo> tasks)
{
    std::lock_guard lock(mutex_);
    active_tasks_ = std::move(tasks);
    for (ActiveTaskInfo& task : active_tasks_) {
        if (task.status.empty()) {
            task.status = "pending";
        }
    }
}

void TaskRunTracker::clear_active_tasks()
{
    std::lock_guard lock(mutex_);
    active_tasks_.clear();
}

std::optional<std::int64_t> TaskRunTracker::active_task_id(std::size_t index) const
{
    std::lock_guard lock(mutex_);
    for (const ActiveTaskInfo& task : active_tasks_) {
        if (task.index == index) {
            if (task.status == "pending" || task.status == "running") {
                return task.task_id;
            }
            return std::nullopt;
        }
    }
    return std::nullopt;
}

std::vector<ActiveTaskInfo> TaskRunTracker::active_tasks() const
{
    std::lock_guard lock(mutex_);
    return active_tasks_;
}

void TaskRunTracker::reset()
{
    std::lock_guard lock(mutex_);
    run_active_ = false;
    run_started_ms_ = 0;
    chains_.clear();
    current_.reset();
    active_tasks_.clear();
}

void TaskRunTracker::update_active_status(std::int64_t task_id, const std::string& status)
{
    if (task_id <= 0) {
        return;
    }
    for (ActiveTaskInfo& task : active_tasks_) {
        if (task.task_id == task_id) {
            task.status = status;
            return;
        }
    }
}

std::optional<std::string> TaskRunTracker::current_chain() const
{
    std::lock_guard lock(mutex_);
    if (!run_active_ || !current_ || *current_ >= chains_.size()) {
        return std::nullopt;
    }
    const ChainState& chain = chains_[*current_];
    if (chain.status != "running") {
        return std::nullopt;
    }
    return chain.task_chain;
}

std::optional<std::size_t> TaskRunTracker::find_chain(std::int64_t task_id) const
{
    if (task_id > 0) {
        for (std::size_t i = chains_.size(); i > 0; --i) {
            if (chains_[i - 1].task_id == task_id) {
                return i - 1;
            }
        }
    }
    return std::nullopt;
}

void TaskRunTracker::observe_task_chain(nlohmann::json& payload)
{
    const std::string action = payload.value("action", std::string { });
    if (action != "start" && action != "completed" && action != "error" && action != "stopped") {
        return;
    }

    const std::int64_t now = int_or_zero(payload, "ts");
    const std::int64_t task_id = int_or_zero(payload, "task_id");
    const std::string task_chain = payload.value("task_chain", std::string { });

    if (action == "start") {
        if (!run_active_) {
            run_active_ = true;
            run_started_ms_ = now;
            chains_.clear();
            current_.reset();
        }
        std::optional<std::size_t> index = find_chain(task_id);
        if (!index) {
            ChainState chain;
            chain.task_id = task_id;
            chain.task_chain = task_chain;
            chains_.push_back(std::move(chain));
            index = chains_.size() - 1;
        }
        ChainState& chain = chains_[*index];
        chain.task_id = task_id;
        chain.task_chain = task_chain;
        chain.status = "running";
        chain.started_ms = now;
        chain.duration_ms.reset();
        chain.error_kind.reset();
        current_ = index;
        update_active_status(task_id, "running");
        return;
    }

    // completed / error / stopped：先按 task_id 找回链，空 payload 的 stopped
    // （core 异常兜底发送 {}）回落到当前活动链
    std::optional<std::size_t> index = find_chain(task_id);
    if (!index && !task_chain.empty() && task_id <= 0) {
        for (std::size_t i = chains_.size(); i > 0; --i) {
            if (chains_[i - 1].task_chain == task_chain) {
                index = i - 1;
                break;
            }
        }
    }
    if (!index && current_ && *current_ < chains_.size()) {
        index = current_;
    }

    if (!index && action != "stopped" && !task_chain.empty()) {
        ChainState chain;
        chain.task_id = task_id;
        chain.task_chain = task_chain;
        chain.started_ms = now;
        chains_.push_back(std::move(chain));
        index = chains_.size() - 1;
    }

    const std::int64_t resolved_task_id = int_or_zero(payload, "task_id");
    if (action == "completed" || action == "error") {
        update_active_status(resolved_task_id, status_for_action(action));
    } else if (action == "stopped") {
        update_active_status(resolved_task_id, "stopped");
    }

    if (index) {
        ChainState& chain = chains_[*index];
        if (action == "stopped" && task_chain.empty() && payload.value("task_chain", std::string { }).empty()) {
            payload["task_chain"] = chain.task_chain;
        }
        if (action == "stopped" && int_or_zero(payload, "task_id") <= 0) {
            payload["task_id"] = chain.task_id;
        }

        const bool keep_completed = action == "stopped" && chain.status == "completed";
        if (!keep_completed) {
            chain.status = status_for_action(action);
        }
        if (!chain.duration_ms) {
            chain.duration_ms = now >= chain.started_ms ? now - chain.started_ms : 0;
        }
        payload["duration_ms"] = *chain.duration_ms;

        if (action == "error") {
            const auto error_it = payload.find("error_kind");
            if (error_it != payload.end() && error_it->is_string()) {
                chain.error_kind = error_it->get<std::string>();
            }
        }

        if (current_ && *current_ == *index) {
            current_.reset();
        }
    }

    if (action == "stopped") {
        // Stop 路径不发 AllTasksCompleted（001 语义）：结束本轮 run，避免残留到下一轮
        run_active_ = false;
        run_started_ms_ = 0;
        current_.reset();
        chains_.clear();
        active_tasks_.clear();
    }
}

void TaskRunTracker::observe_completed(nlohmann::json& payload)
{
    const std::int64_t now = int_or_zero(payload, "ts");
    const std::int64_t duration = run_active_ && now >= run_started_ms_ ? now - run_started_ms_ : 0;
    payload["duration_ms"] = duration;

    nlohmann::json chains = nlohmann::json::array();
    for (const ChainState& chain : chains_) {
        const std::int64_t chain_duration = chain.duration_ms.value_or(
            now >= chain.started_ms ? now - chain.started_ms : 0);
        nlohmann::json item = {
            { "task_id", chain.task_id },
            { "task_chain", chain.task_chain },
            { "status", chain.status },
            { "duration_ms", chain_duration },
            { "error_kind", chain.error_kind ? nlohmann::json(*chain.error_kind) : nlohmann::json(nullptr) },
        };
        chains.push_back(std::move(item));
    }
    payload["chains"] = std::move(chains);
    if (!payload.contains("finished_tasks") || !payload.at("finished_tasks").is_array()) {
        payload["finished_tasks"] = nlohmann::json::array();
    }

    run_active_ = false;
    run_started_ms_ = 0;
    current_.reset();
    chains_.clear();
    active_tasks_.clear();
}

} // namespace maaweb::webui::tasks
