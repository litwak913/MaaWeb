#include "tasks/task_executor.h"

#include "tasks/task_registry.h"
#include "tasks/task_run_tracker.h"

#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#include <ranges>
#include <utility>
#include <vector>

namespace maaweb::webui::tasks {

bool in_start_selection(const nlohmann::json& queue, const StartSelection& selection, std::size_t index)
{
    if (index >= queue.size())
        return false;
    if (selection.kind == StartSelectionKind::Once)
        return index == selection.index;
    return (selection.kind == StartSelectionKind::AllEnabled || index >= selection.index)
        && queue.at(index).at("enabled").get<bool>();
}

namespace {

    // 调用前已检查下标。按需遍历原下标，预检只需找到第一条。
    auto selected_indices(const nlohmann::json& queue, const StartSelection& selection)
    {
        const auto first = selection.kind == StartSelectionKind::AllEnabled ? 0 : selection.index;
        const bool once = selection.kind == StartSelectionKind::Once;
        return std::views::iota(first, once ? first + 1 : queue.size())
            | std::views::filter([&](std::size_t index) {
                  return in_start_selection(queue, selection, index);
              });
    }

} // namespace

const char* start_queue_error_code(StartQueueError error)
{
    switch (error) {
    case StartQueueError::None:
        return "";
    case StartQueueError::TaskRunning:
        return "task_running";
    case StartQueueError::NotConnected:
        return "not_connected";
    case StartQueueError::NoEnabledTasks:
        return "no_enabled_tasks";
    case StartQueueError::AppendFailed:
        return "task_append_failed";
    case StartQueueError::StartFailed:
        return "start_failed";
    case StartQueueError::IndexOutOfRange:
        return "task_not_found";
    case StartQueueError::InfrastPlanUnavailable:
        return "infrast_plan_unavailable";
    case StartQueueError::UnknownTaskType:
        return "unknown_task_type";
    }
    return "internal";
}

nlohmann::json StartQueueResult::error_params() const
{
    if (error == StartQueueError::AppendFailed || error == StartQueueError::UnknownTaskType) {
        return { { "index", index }, { "type", type } };
    }
    if (error == StartQueueError::IndexOutOfRange || error == StartQueueError::InfrastPlanUnavailable) {
        return { { "index", index } };
    }
    return nullptr;
}

StartQueueResult validate_start_selection(const nlohmann::json& normalized_queue,
    const StartSelection& selection)
{
    if (selection.kind != StartSelectionKind::AllEnabled && selection.index >= normalized_queue.size()) {
        return { StartQueueError::IndexOutOfRange, selection.index };
    }
    auto selected = selected_indices(normalized_queue, selection);
    if (selected.empty()) {
        return { StartQueueError::NoEnabledTasks };
    }
    // 未登记类型不能追加到 core：选区内出现即拒绝启动（未选中或已禁用的未知条目不阻塞）。
    for (const auto index : selected) {
        const auto& type = normalized_queue.at(index).at("type").get_ref<const std::string&>();
        if (find_task_type(type) == nullptr) {
            return { StartQueueError::UnknownTaskType, index, type };
        }
    }
    return { };
}

StartQueueResult start_task_queue(core::MaaCoreAdapter& core_adapter,
    const nlohmann::json& normalized_queue, TaskRunTracker& tracker,
    const StartSelection& selection, const TaskContext& context,
    const InfrastPlanResolver& infrast)
{
    if (core_adapter.running()) {
        return { StartQueueError::TaskRunning };
    }
    if (!core_adapter.connected()) {
        return { StartQueueError::NotConnected };
    }

    if (const auto check = validate_start_selection(normalized_queue, selection); !check.ok()) {
        return check;
    }

    // 预检与追加之间文件可能已变化：追加前把逻辑 ID 展开为绝对路径并复核。
    std::map<std::size_t, nlohmann::json> infrast_params;
    for (const auto index : selected_indices(normalized_queue, selection)) {
        const auto& entry = normalized_queue.at(index);
        if (entry.at("type") != "Infrast") {
            continue;
        }
        auto params = entry.at("params");
        if (const auto failure = expand_infrast_params(params, infrast)) {
            spdlog::warn("基建方案解析失败，拒绝启动: index={} field={} reason={}", index,
                failure->field, failure->reason);
            return { StartQueueError::InfrastPlanUnavailable, index, "Infrast" };
        }
        infrast_params.emplace(index, std::move(params));
    }

    // 防御性清空：正常情况下空闲态队列已空；若上次异常留下残留，
    // 在追加本轮队列前先清掉，保证本轮只执行配置里的条目。
    if (!core_adapter.clear_tasks()) {
        spdlog::warn("启动任务队列前清空 core 待跑队列失败（可能状态未收敛）");
        return { StartQueueError::StartFailed };
    }

    std::vector<ActiveTaskInfo> active;
    std::string ids;
    for (const auto index : selected_indices(normalized_queue, selection)) {
        const auto fight = selection.fights.find(index);
        if (fight != selection.fights.end() && !fight->second.skip.empty())
            continue;
        const auto& entry = normalized_queue.at(index);
        const auto& type = entry.at("type").get_ref<const std::string&>();
        auto params = entry.at("params");
        if (const auto resolved = infrast_params.find(index); resolved != infrast_params.end())
            params = resolved->second;
        if (fight != selection.fights.end())
            fight->second.apply(params);
        // 加急许可只在本次启动注入：不写回已保存队列，也不进入下一轮。
        const bool expedite_once
            = type == "Recruit" && selection.recruit_expedite_once.contains(index);
        if (expedite_once)
            params["expedite"] = true;
        const nlohmann::json* gui = entry.contains("gui") ? &entry.at("gui") : nullptr;
        apply_derived_task_params(type, params, context, gui);
        const core::TaskId task_id = core_adapter.append_task(type, params);
        if (task_id <= core::kInvalidTaskId) {
            spdlog::warn("追加任务失败，回滚待跑队列: index={} type={}", index, type);
            core_adapter.clear_tasks();
            return { StartQueueError::AppendFailed, index, type };
        }
        spdlog::debug("任务已加入 core 待跑队列: index={} type={} task_id={}", index, type,
            task_id);
        active.push_back({ index, type, task_id });
        if (fight != selection.fights.end())
            active.back().fight = fight->second;
        if (expedite_once)
            active.back().expedite_once = true;
        if (!ids.empty()) {
            ids += ", ";
        }
        ids += type + "#" + std::to_string(task_id);
    }

    const auto count = active.size();
    tracker.register_active_tasks(
        std::move(active), selection.tool, context.client_type, core_adapter.mode());
    if (!core_adapter.start()) {
        spdlog::warn("core 启动失败，清空本轮任务并重置跟踪状态");
        tracker.clear_active_tasks();
        core_adapter.clear_tasks();
        return { StartQueueError::StartFailed };
    }

    spdlog::info("任务队列已启动: {} 条 [{}]", count, ids);
    return { };
}

StartQueueResult start_task_queue(core::MaaCoreAdapter& core_adapter,
    const nlohmann::json& normalized_queue, TaskRunTracker& tracker,
    const StartSelection& selection, std::string_view client_type,
    const InfrastPlanResolver& infrast)
{
    return start_task_queue(core_adapter, normalized_queue, tracker, selection,
        TaskContext { std::string(client_type), false }, infrast);
}

} // namespace maaweb::webui::tasks
