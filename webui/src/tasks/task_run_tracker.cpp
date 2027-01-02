#include "tasks/task_run_tracker.h"

#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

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

} // namespace

bool TaskRunTracker::observe(std::string_view type, nlohmann::json& payload)
{
    if (!payload.is_object()) {
        return false;
    }
    std::lock_guard lock(mutex_);
    if (tool_) {
        payload["run_source"] = "tool";
    }
    if (type == "task_chain") {
        const auto chain = payload.value("task_chain", "");
        if ((chain == "Depot" || chain == "OperBox" || (tool_ && chain == "Recruit"))
            && payload.value("action", "") == "start"
            && owns_task(int_or_zero(payload, "task_id"))) {
            payload["client_type"] = client_type_;
            payload["core_mode"] = core_mode_;
        }
        if (!tool_) {
            const auto task_id = int_or_zero(payload, "task_id");
            for (const auto& task : active_tasks_) {
                if (task.task_id == task_id) {
                    payload["index"] = task.index;
                    break;
                }
            }
        }
        return observe_task_chain(payload);
    }
    if (type == "completed") {
        return observe_completed(payload);
    }
    return true;
}

void TaskRunTracker::register_active_tasks(std::vector<ActiveTaskInfo> tasks, bool tool,
    std::string_view client_type, std::string_view core_mode)
{
    std::lock_guard lock(mutex_);
    tool_ = tool;
    client_type_ = client_type;
    core_mode_ = core_mode;
    // 原子开启新一轮：先丢弃上轮全部链状态，再写入本轮映射，杜绝上轮迟到终态误清本轮
    run_active_ = false;
    run_started_ms_ = 0;
    chains_.clear();
    current_.reset();
    active_tasks_ = std::move(tasks);
    for (ActiveTaskInfo& task : active_tasks_) {
        if (task.status.empty()) {
            task.status = "pending";
        }
    }
    spdlog::debug("运行跟踪器登记活动任务: {} 条", active_tasks_.size());
}

std::string TaskRunTracker::tool_type() const
{
    std::lock_guard lock(mutex_);
    return tool_ && !active_tasks_.empty() ? active_tasks_.front().type : "";
}

void TaskRunTracker::clear_active_tasks()
{
    std::lock_guard lock(mutex_);
    tool_ = false;
    active_tasks_.clear();
    spdlog::debug("运行跟踪器清空活动任务");
}

std::optional<ActiveTaskInfo> TaskRunTracker::active_task(std::size_t index) const
{
    std::lock_guard lock(mutex_);
    if (tool_)
        return std::nullopt;
    for (const auto& task : active_tasks_) {
        if (task.index == index && (task.status == "pending" || task.status == "running"))
            return task;
    }
    return std::nullopt;
}

std::optional<RecordTarget> TaskRunTracker::record_target(std::int64_t task_id, std::string_view chain) const
{
    std::lock_guard lock(mutex_);
    if (task_id <= 0 || tool_ || !run_active_ || !current_ || client_type_.empty())
        return std::nullopt;
    const auto& current = chains_.at(*current_);
    if (current.task_id != task_id || current.task_chain != chain || current.status != "running")
        return std::nullopt;
    for (const auto& task : active_tasks_) {
        if (task.task_id == task_id && task.type == chain && task.status == "running" && task.record_ids.entry)
            return RecordTarget { task.index, task.type, client_type_, task.record_ids };
    }
    return std::nullopt;
}

std::optional<std::int64_t> TaskRunTracker::active_task_id(std::size_t index) const
{
    if (const auto task = active_task(index))
        return task->task_id;
    return std::nullopt;
}

bool TaskRunTracker::expedite_once(std::int64_t id) const
{
    std::lock_guard lock(mutex_);
    for (const auto& task : active_tasks_) {
        if (task.task_id == id)
            return task.expedite_once;
    }
    return false;
}

std::vector<ActiveTaskInfo> TaskRunTracker::active_tasks() const
{
    std::lock_guard lock(mutex_);
    if (tool_)
        return { };
    return active_tasks_;
}

void TaskRunTracker::reset()
{
    std::lock_guard lock(mutex_);
    tool_ = false;
    run_active_ = false;
    run_started_ms_ = 0;
    chains_.clear();
    current_.reset();
    active_tasks_.clear();
    spdlog::debug("运行跟踪器已重置");
}

bool TaskRunTracker::owns_task(std::int64_t task_id) const
{
    if (task_id <= 0) {
        return false;
    }
    return std::any_of(active_tasks_.begin(), active_tasks_.end(),
        [task_id](const ActiveTaskInfo& task) { return task.task_id == task_id; });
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

bool TaskRunTracker::observe_task_chain(nlohmann::json& payload)
{
    const std::string action = payload.value("action", std::string { });
    if (action != "start" && action != "completed" && action != "error" && action != "stopped") {
        return false;
    }

    const std::int64_t now = int_or_zero(payload, "ts");
    const std::int64_t task_id = int_or_zero(payload, "task_id");
    const std::string task_chain = payload.value("task_chain", std::string { });
    spdlog::debug("任务链状态事件: action={} chain={} task_id={}", action, task_chain, task_id);

    if (action == "start") {
        // 已登记本轮映射时，非本轮 task_id 的 start 属跨轮迟到事件，不得劫持新轮
        if (!active_tasks_.empty() && task_id > 0 && !owns_task(task_id)) {
            spdlog::debug("忽略跨轮迟到 start: chain={} task_id={}", task_chain, task_id);
            return false;
        }
        if (!run_active_) {
            run_active_ = true;
            run_started_ms_ = now;
            chains_.clear();
            current_.reset();
        }
        std::optional<std::size_t> index = find_chain(task_id);
        if (!index) {
            chains_.emplace_back();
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
        return true;
    }

    // completed / error / stopped：先按 task_id 找回链；无 task_id 的事件
    // （如 core 异常兜底 {} 的 stopped）才允许按 task_chain 或当前链兜底
    std::optional<std::size_t> index = find_chain(task_id);
    if (!index && !task_chain.empty() && task_id <= 0) {
        for (std::size_t i = chains_.size(); i > 0; --i) {
            if (chains_[i - 1].task_chain == task_chain) {
                index = i - 1;
                break;
            }
        }
    }

    const bool has_current = current_.has_value() && *current_ < chains_.size();
    if (!active_tasks_.empty()) {
        // 本轮由 start 登记：只对属于本轮映射或链集合的事件生效
        if (task_id > 0 && !owns_task(task_id)) {
            spdlog::debug("忽略跨轮迟到终态: action={} chain={} task_id={}", action,
                task_chain, task_id);
            return false;
        }
        if (!index) {
            // 无 task_id 兜底事件：仅在本轮确有活动链可停时接受，避免开轮间隙旧 {} stopped 误停新轮
            if (task_id <= 0 && run_active_ && has_current) {
                index = current_;
            } else {
                spdlog::debug("忽略无匹配目标的任务链终态: action={} task_id={}", action, task_id);
                return false;
            }
        }
    } else if (!index) {
        // 被动跟踪（未登记 active 映射）：不回退篡改非匹配 task_id 的当前链
        if (task_id <= 0 && run_active_ && has_current) {
            spdlog::debug("任务链事件缺少 task_id，回退当前活动链: action={} chain={}", action,
                task_chain);
            index = current_;
        } else if (action != "stopped" && run_active_ && !task_chain.empty()) {
            spdlog::warn("任务链事件缺少 start 记录，补建链状态: action={} chain={} task_id={}",
                action, task_chain, task_id);
            ChainState chain;
            chain.task_id = task_id;
            chain.task_chain = task_chain;
            chain.started_ms = now;
            chains_.push_back(std::move(chain));
            index = chains_.size() - 1;
        } else {
            // 空闲期或非当前活动链的陈旧终态：直接过滤，不广播空/误导性 stopped
            spdlog::debug("忽略陈旧任务链终态: action={} chain={} task_id={}", action,
                task_chain, task_id);
            return false;
        }
    }

    ChainState& chain = chains_[*index];
    if (!chain.duration_ms) {
        chain.duration_ms = now >= chain.started_ms ? now - chain.started_ms : 0;
    }
    payload["duration_ms"] = *chain.duration_ms;
    if (action == "stopped") {
        if (task_chain.empty()) {
            spdlog::debug("stopped 事件缺少 task_chain，按当前链补全: chain={}", chain.task_chain);
            payload["task_chain"] = chain.task_chain;
        }
        if (task_id <= 0) {
            spdlog::debug("stopped 事件缺少 task_id，按当前链补全: task_id={}", chain.task_id);
            payload["task_id"] = chain.task_id;
        }

        // Stop 路径不发 AllTasksCompleted，在此结束本轮 run，避免残留到下一轮。
        tool_ = false;
        run_active_ = false;
        run_started_ms_ = 0;
        current_.reset();
        chains_.clear();
        active_tasks_.clear();
        return true;
    }
    chain.status = action;
    update_active_status(chain.task_id, action);
    if (action == "error") {
        const auto error_it = payload.find("error_kind");
        if (error_it != payload.end() && error_it->is_string()) {
            chain.error_kind = error_it->get<std::string>();
        }
    }
    if (current_ == index) {
        current_.reset();
    }
    return true;
}

bool TaskRunTracker::observe_completed(nlohmann::json& payload)
{
    const std::int64_t task_id = int_or_zero(payload, "task_id");
    if (!active_tasks_.empty()) {
        if (task_id > 0 && !owns_task(task_id)) {
            spdlog::debug("忽略跨轮迟到 AllTasksCompleted: task_id={}", task_id);
            return false;
        }
        if (task_id <= 0 && !run_active_) {
            spdlog::debug("忽略本轮尚未开链的 AllTasksCompleted");
            return false;
        }
    } else if (!run_active_) {
        // 被动模式下本轮已收尾（或从未开跑）：迟到的重复汇总不再广播
        spdlog::debug("忽略空闲期迟到 AllTasksCompleted: task_id={}", task_id);
        return false;
    }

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
    spdlog::debug("本轮任务全部完成: chains={} duration={}ms", chains_.size(), duration);

    tool_ = false;
    run_active_ = false;
    run_started_ms_ = 0;
    current_.reset();
    chains_.clear();
    active_tasks_.clear();
    return true;
}

} // namespace maaweb::webui::tasks
