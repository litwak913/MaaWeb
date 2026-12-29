#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json.hpp>

namespace maaweb::webui::core {
class MaaCoreAdapter;
}

namespace maaweb::webui::tasks {

class TaskRunTracker;

// 已存队列读取和运行中改参的领域错误；由 HTTP 层映射为稳定错误码与状态码。
struct QueueControlError {
    enum class Kind {
        InvalidQueue, // task_queue 非数组（当前配置损坏）
        InvalidEntry, // 当前配置的队列条目校验失败
        StructureLocked, // 运行中不可修改队列结构
        TaskParamsRejected, // core 拒绝参数热更新
    };

    Kind kind = Kind::InvalidQueue;
    std::size_t index = 0;
    std::string field;
    std::string reason;
    std::string type;
};

// 从配置快照读取并规范化 task_queue；缺席或 null 视为空队列。
std::optional<QueueControlError> normalized_current_queue(
    const nlohmann::json& doc, nlohmann::json& out);

// 两个热更新入口均要求调用方持有 runtime_mutex、已确认 core 运行中，传入规范化条目。
// 单条：启用且仍活动的任务即使参数未变也下发，成功时 live=true。
std::optional<QueueControlError> apply_live_task_params(core::MaaCoreAdapter& core_adapter,
    const TaskRunTracker& tracker, std::size_t index, const nlohmann::json& entry,
    bool& live, std::string_view client_type);

// 批量：先拒绝结构变化，再仅对参数变化的条目执行单条热更新。
std::optional<QueueControlError> apply_live_param_changes(core::MaaCoreAdapter& core_adapter,
    const TaskRunTracker& tracker, const nlohmann::json& current_queue,
    const nlohmann::json& incoming_queue, std::vector<std::size_t>& live_indices,
    std::string_view client_type);

} // namespace maaweb::webui::tasks
