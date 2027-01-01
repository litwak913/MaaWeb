#pragma once

#include "tasks/task_registry.h"

#include <cstddef>
#include <string>

#include <nlohmann/json.hpp>

namespace maaweb::webui::tasks {

// 单条队列条目校验 + 规范化结果。
// 规范化输出为 {type, enabled, params}，可选 name / gui 仅在规范化后非空时输出；
// params 移除全局派生字段，仅为缺失的 SwitchTheme.themes 补默认值。
struct EntryValidation {
    bool ok = true;
    std::string field; // 条目键或 params / gui 内部字段路径
    std::string reason; // unknown_type / invalid_type / invalid_enabled /
                        // invalid_params_type / missing_field / invalid_field / invalid_range
    nlohmann::json normalized;
};

EntryValidation validate_task_entry(const nlohmann::json& entry,
    const TaskContext& context = TaskContext { });

// 整队列校验：输入须为数组；允许空、允许重复 type、保留顺序。
struct QueueValidation {
    bool ok = true;
    std::size_t index = 0; // 失败条目的下标（队列结构错误时 0）
    std::string field;
    std::string reason;
    nlohmann::json normalized = nlohmann::json::array();
};

QueueValidation validate_task_queue(const nlohmann::json& queue,
    const TaskContext& context = TaskContext { });

// 两份已规范化队列的结构是否一致（长度 + 每条 type/enabled/name；不比较 params、gui）。
bool same_queue_structure(const nlohmann::json& lhs, const nlohmann::json& rhs);

} // namespace maaweb::webui::tasks
