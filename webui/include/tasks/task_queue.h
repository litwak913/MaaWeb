#pragma once

#include "tasks/task_registry.h"

#include <cstddef>
#include <string>

#include <nlohmann/json.hpp>

namespace maaweb::webui::tasks {

// 单条队列条目校验 + 规范化结果（M3 Q4/Q11）。
// 规范化输出恒为 {type, enabled, params} 三字段；params 原样保留（不注入默认值）。
struct EntryValidation {
    bool ok = true;
    std::string field; // "type" / "enabled" / "params" / "params.<field>" / 未知条目键
    std::string reason; // unknown_type / invalid_type / invalid_enabled /
                        // invalid_params_type / missing_field / invalid_field / invalid_range
    nlohmann::json normalized;
};

EntryValidation validate_task_entry(const nlohmann::json& entry);

// 整队列校验：输入须为数组；允许空、允许重复 type、保留顺序。
struct QueueValidation {
    bool ok = true;
    std::size_t index = 0; // 失败条目的下标（队列结构错误时 0）
    std::string field;
    std::string reason;
    nlohmann::json normalized = nlohmann::json::array();
};

QueueValidation validate_task_queue(const nlohmann::json& queue);

} // namespace maaweb::webui::tasks
