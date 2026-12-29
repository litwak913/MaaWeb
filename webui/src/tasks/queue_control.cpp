#include "tasks/queue_control.h"

#include "core/maa_core_adapter.h"
#include "tasks/task_queue.h"
#include "tasks/task_registry.h"
#include "tasks/task_run_tracker.h"

#include <spdlog/spdlog.h>

#include <utility>

namespace maaweb::webui::tasks {

std::optional<QueueControlError> normalized_current_queue(
    const nlohmann::json& doc, nlohmann::json& out)
{
    const auto queue = doc.find("task_queue");
    if (queue == doc.end() || queue->is_null()) {
        out = nlohmann::json::array();
        return std::nullopt;
    }
    if (!queue->is_array()) {
        spdlog::warn("当前配置 task_queue 不是数组");
        return QueueControlError { QueueControlError::Kind::InvalidQueue };
    }
    QueueValidation validation = validate_task_queue(*queue);
    if (!validation.ok) {
        spdlog::warn("当前配置任务队列无效: index={} field={} reason={}",
            validation.index, validation.field, validation.reason);
        return QueueControlError { QueueControlError::Kind::InvalidEntry,
            validation.index, std::move(validation.field), std::move(validation.reason) };
    }
    out = std::move(validation.normalized);
    return std::nullopt;
}

std::optional<QueueControlError> apply_live_task_params(core::MaaCoreAdapter& core_adapter,
    const TaskRunTracker& tracker, std::size_t index, const nlohmann::json& entry,
    bool& live, std::string_view client_type)
{
    live = false;
    if (!entry.at("enabled").get<bool>()) {
        return std::nullopt;
    }
    const auto task_id = tracker.active_task_id(index);
    if (!task_id) {
        return std::nullopt;
    }
    const auto& type = entry.at("type").get_ref<const std::string&>();
    auto params = entry.at("params");
    apply_derived_task_params(type, params, client_type);
    if (!core_adapter.set_task_params(static_cast<core::TaskId>(*task_id), params)) {
        spdlog::warn("任务参数热更新被 core 拒绝: index={} type={} task_id={}",
            index, type, *task_id);
        return QueueControlError {
            QueueControlError::Kind::TaskParamsRejected, index, { }, { }, type
        };
    }
    spdlog::info("任务参数热更新已下发: index={} type={} task_id={}", index, type, *task_id);
    live = true;
    return std::nullopt;
}

std::optional<QueueControlError> apply_live_param_changes(core::MaaCoreAdapter& core_adapter,
    const TaskRunTracker& tracker, const nlohmann::json& current_queue,
    const nlohmann::json& incoming_queue, std::vector<std::size_t>& live_indices,
    std::string_view client_type)
{
    live_indices.clear();
    if (!same_queue_structure(current_queue, incoming_queue)) {
        spdlog::warn("运行中任务队列结构不可变");
        return QueueControlError { QueueControlError::Kind::StructureLocked };
    }
    for (std::size_t index = 0; index < incoming_queue.size(); ++index) {
        const nlohmann::json& incoming = incoming_queue.at(index);
        if (incoming.at("params") == current_queue.at(index).at("params")) {
            continue;
        }
        bool live = false;
        if (auto error = apply_live_task_params(core_adapter, tracker, index, incoming,
                live, client_type)) {
            return error;
        }
        if (live) {
            live_indices.push_back(index);
        }
    }
    return std::nullopt;
}

} // namespace maaweb::webui::tasks
