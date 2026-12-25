#include "tasks/task_executor.h"

#include "core/maa_core_adapter.h"
#include "tasks/task_registry.h"
#include "tasks/task_run_tracker.h"

#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#include <utility>
#include <vector>

namespace maaweb::webui::tasks {

namespace {

    struct SelectionPlan {
        StartQueueResult error;
        std::vector<std::pair<std::size_t, const nlohmann::json*>> entries;
    };

    SelectionPlan plan_start_selection(const nlohmann::json& normalized_queue,
        StartSelection selection)
    {
        // 按选区选中条目，保留原顺序与原下标（错误定位用）
        const std::size_t queue_size = normalized_queue.is_array() ? normalized_queue.size() : 0;
        if (selection.kind != StartSelectionKind::AllEnabled && selection.index >= queue_size) {
            SelectionPlan plan;
            plan.error.error = StartQueueError::IndexOutOfRange;
            plan.error.index = selection.index;
            return plan;
        }
        SelectionPlan plan;
        if (normalized_queue.is_array()) {
            for (std::size_t index = 0; index < normalized_queue.size(); ++index) {
                const nlohmann::json& entry = normalized_queue.at(index);
                if (!entry.is_object()) {
                    continue;
                }
                const auto enabled_it = entry.find("enabled");
                const bool is_enabled = enabled_it == entry.end() || !enabled_it->is_boolean()
                    || enabled_it->get<bool>();
                bool selected = false;
                switch (selection.kind) {
                case StartSelectionKind::AllEnabled:
                    selected = is_enabled;
                    break;
                case StartSelectionKind::Once:
                    selected = index == selection.index;
                    break;
                case StartSelectionKind::FromHere:
                    selected = index >= selection.index && is_enabled;
                    break;
                }
                if (selected) {
                    plan.entries.emplace_back(index, &entry);
                }
            }
        }
        if (plan.entries.empty()) {
            plan.error.error = StartQueueError::NoEnabledTasks;
        }
        return plan;
    }

} // namespace

StartQueueResult validate_start_selection(const nlohmann::json& normalized_queue,
    StartSelection selection)
{
    return plan_start_selection(normalized_queue, selection).error;
}

StartQueueResult start_task_queue(core::MaaCoreAdapter& core_adapter,
    const nlohmann::json& normalized_queue, TaskRunTracker* tracker,
    StartSelection selection, std::string_view client_type)
{
    if (core_adapter.running()) {
        return { StartQueueError::TaskRunning };
    }
    if (!core_adapter.connected()) {
        return { StartQueueError::NotConnected };
    }

    SelectionPlan plan = plan_start_selection(normalized_queue, selection);
    if (plan.error.error != StartQueueError::None) {
        return plan.error;
    }
    const auto& enabled = plan.entries;

    // 防御性清空：正常情况下空闲态队列已空；若上次异常留下残留，
    // 在追加本轮队列前先清掉，保证本轮只执行配置里的条目。
    if (!core_adapter.clear_tasks()) {
        spdlog::warn("启动任务队列前清空 core 待跑队列失败（可能状态未收敛）");
        return { StartQueueError::StartFailed };
    }

    StartQueueResult result;
    for (const auto& [index, entry] : enabled) {
        const std::string type = entry->at("type").get<std::string>();
        const nlohmann::json raw_params
            = entry->contains("params") ? entry->at("params") : nlohmann::json::object();
        const nlohmann::json params
            = with_derived_task_params(type, raw_params, client_type);
        const core::TaskId task_id = core_adapter.append_task(type, params);
        if (task_id <= core::kInvalidTaskId) {
            spdlog::warn("追加任务失败，回滚待跑队列: index={} type={}", index, type);
            core_adapter.clear_tasks();
            result.error = StartQueueError::AppendFailed;
            result.index = index;
            result.type = type;
            result.tasks.clear();
            return result;
        }
        spdlog::debug("任务已加入 core 待跑队列: index={} type={} task_id={}", index, type,
            task_id);
        result.tasks.push_back(AppendedTask { index, type, task_id });
        ++result.appended;
    }

    if (tracker != nullptr) {
        std::vector<ActiveTaskInfo> active;
        active.reserve(result.tasks.size());
        for (const AppendedTask& task : result.tasks) {
            active.push_back(ActiveTaskInfo { task.index, task.type, task.task_id, "pending" });
        }
        tracker->register_active_tasks(std::move(active));
    }

    if (!core_adapter.start()) {
        spdlog::warn("core 启动失败，清空本轮任务并重置跟踪状态");
        if (tracker != nullptr) {
            tracker->clear_active_tasks();
        }
        core_adapter.clear_tasks();
        result.tasks.clear();
        result.error = StartQueueError::StartFailed;
        return result;
    }

    spdlog::debug("任务队列已提交 core 启动: {} 条", result.appended);
    return result;
}

} // namespace maaweb::webui::tasks
