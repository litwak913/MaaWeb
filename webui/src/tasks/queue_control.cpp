#include "tasks/queue_control.h"

#include "config/config_store.h"
#include "core/maa_core_adapter.h"
#include "tasks/task_queue.h"
#include "tasks/task_registry.h"
#include "tasks/task_run_tracker.h"

#include <spdlog/spdlog.h>

#include <cstdint>
#include <utility>

namespace maaweb::webui::tasks {

std::optional<QueueControlError> normalized_current_queue(
    const config::ConfigStore& config_store, nlohmann::json& out)
{
    nlohmann::json queue = nlohmann::json::array();
    const nlohmann::json doc = config_store.document();
    if (const auto it = doc.find("task_queue"); it != doc.end() && !it->is_null()) {
        if (!it->is_array()) {
            spdlog::warn("当前配置 task_queue 不是数组，无法执行运行中操作");
            return QueueControlError { QueueControlError::Kind::InvalidQueue };
        }
        queue = *it;
    }
    const QueueValidation validation = validate_task_queue(queue);
    if (!validation.ok) {
        spdlog::warn("当前配置任务队列无效: index={} field={} reason={}",
            validation.index, validation.field, validation.reason);
        return QueueControlError {
            QueueControlError::Kind::InvalidEntry,
            validation.index,
            validation.field,
            validation.reason,
            { },
        };
    }
    out = validation.normalized;
    return std::nullopt;
}

std::optional<QueueControlError> apply_live_param_changes(core::MaaCoreAdapter* core_adapter,
    TaskRunTracker& tracker, const nlohmann::json& current_queue,
    const nlohmann::json& incoming_queue, std::vector<std::size_t>& live_indices,
    std::string_view client_type)
{
    live_indices.clear();
    if (!core_adapter || !core_adapter->running()) {
        return std::nullopt;
    }
    for (std::size_t index = 0; index < incoming_queue.size(); ++index) {
        const nlohmann::json& incoming = incoming_queue.at(index);
        const nlohmann::json& current = current_queue.at(index);
        const nlohmann::json params
            = incoming.contains("params") ? incoming.at("params") : nlohmann::json::object();
        const nlohmann::json current_params
            = current.contains("params") ? current.at("params") : nlohmann::json::object();
        if (params == current_params) {
            continue;
        }
        const auto enabled_it = incoming.find("enabled");
        const bool enabled = enabled_it == incoming.end() || !enabled_it->is_boolean()
            || enabled_it->get<bool>();
        if (!enabled) {
            continue;
        }
        const std::optional<std::int64_t> task_id = tracker.active_task_id(index);
        if (!task_id) {
            continue; // 已完成/无 core 映射：仅保存配置，下次启动生效
        }
        const std::string type = incoming.value("type", std::string { });
        const nlohmann::json live_params
            = with_derived_task_params(type, params, client_type);
        if (!core_adapter->set_task_params(static_cast<core::TaskId>(*task_id), live_params)) {
            spdlog::warn("任务参数热更新被 core 拒绝: index={} type={} task_id={}",
                index, type, *task_id);
            return QueueControlError {
                QueueControlError::Kind::TaskParamsRejected,
                index,
                { },
                { },
                type,
            };
        }
        spdlog::info("任务参数热更新已下发: index={} type={} task_id={}",
            index, type, *task_id);
        live_indices.push_back(index);
    }
    return std::nullopt;
}

} // namespace maaweb::webui::tasks
