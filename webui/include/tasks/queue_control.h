#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json.hpp>

namespace maaweb::webui::config {
class ConfigStore;
}

namespace maaweb::webui::core {
class MaaCoreAdapter;
}

namespace maaweb::webui::tasks {

class TaskRunTracker;

// 运行中队列控制的领域错误；由 HTTP 层映射为稳定错误码与状态码。
struct QueueControlError {
    enum class Kind {
        InvalidQueue, // task_queue 非数组（当前配置损坏）
        InvalidEntry, // 队列条目校验失败
        TaskParamsRejected, // core 拒绝参数热更新
    };

    Kind kind = Kind::InvalidQueue;
    std::size_t index = 0;
    std::string field;
    std::string reason;
    std::string type;
};

// 以下操作均要求调用方已持有 runtime_mutex。

// 读取当前配置 task_queue 并规范化；损坏时返回错误
std::optional<QueueControlError> normalized_current_queue(
    const config::ConfigStore& config_store, nlohmann::json& out);

// 运行中改参下发：对已启用且仍活动（pending/running）的条目调用
// core.set_task_params；disabled/已完成条目跳过（仅落盘，live=false）。
// 下发前按 client_type 注入/覆盖全局派生字段（client_type/server）。
// 调用方须已确认两份队列结构一致。
std::optional<QueueControlError> apply_live_param_changes(core::MaaCoreAdapter* core_adapter,
    TaskRunTracker& tracker, const nlohmann::json& current_queue,
    const nlohmann::json& incoming_queue, std::vector<std::size_t>& live_indices,
    std::string_view client_type = "Official");

} // namespace maaweb::webui::tasks
