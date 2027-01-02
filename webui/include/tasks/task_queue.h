#pragma once

#include "tasks/task_registry.h"

#include <cstddef>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace maaweb::webui::tasks {

// 未在任务注册表登记的类型（UserDataUpdate / DepotMaintain 等 WPF 侧任务）如何处置。
enum class UnknownTaskType {
    Reject, // 写入请求与单项改参：直接拒绝（unknown_type）
    Preserve, // 已存队列读取与整份保存：结构校验后原样保留并上报，不做类型级参数校验
};

// 队列中未登记类型的条目（仅 Preserve 模式可能产出，按原顺序上报）。
struct UnknownTaskEntry {
    std::size_t index = 0;
    std::string type;
};

// 单条队列条目校验 + 规范化结果。
// 规范化输出为 {type, enabled, params}，可选 name / gui 仅在规范化后非空时输出；
// params 移除全局派生字段，仅为缺失的 SwitchTheme.themes 补默认值。
struct EntryValidation {
    bool ok = true;
    std::string field; // 条目键或 params / gui 内部字段路径
    std::string reason; // unknown_type / invalid_type / invalid_enabled /
                        // invalid_params_type / missing_field / invalid_field / invalid_range
    nlohmann::json normalized;
    // Preserve 模式下该条目类型未登记：normalized 为结构校验后的原样副本。
    bool unknown_type = false;
};

EntryValidation validate_task_entry(const nlohmann::json& entry,
    const TaskContext& context = TaskContext { },
    UnknownTaskType unknown = UnknownTaskType::Reject);

// 读取已规范化条目的有效偏好，仅返回已知开关。默认值不写回配置或 core 参数。
nlohmann::json mall_gui_switches(const nlohmann::json& entry);
nlohmann::json award_gui_switches(const nlohmann::json& entry);

// 整队列校验：输入须为数组；允许空、允许重复 type、保留顺序。
struct QueueValidation {
    bool ok = true;
    std::size_t index = 0; // 失败条目的下标（队列结构错误时 0）
    std::string field;
    std::string reason;
    nlohmann::json normalized = nlohmann::json::array();
    std::vector<UnknownTaskEntry> unknown; // 未登记类型的条目（Preserve 模式）
};

QueueValidation validate_task_queue(const nlohmann::json& queue,
    const TaskContext& context = TaskContext { },
    UnknownTaskType unknown = UnknownTaskType::Reject);

// 两份已规范化队列的结构是否一致（长度 + 每条 type/enabled/name；不比较 params、gui）。
bool same_queue_structure(const nlohmann::json& lhs, const nlohmann::json& rhs);

} // namespace maaweb::webui::tasks
