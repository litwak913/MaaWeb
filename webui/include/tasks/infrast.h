#pragma once

#include "tasks/entry_decision.h"
#include "tasks/task_registry.h"

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace maaweb::webui::tasks {

// params 已通过任务描述符校验。房间表与 facility 失配时清除旧表，前端按参数重新派生。
ParamFailure normalize_infrast_gui(nlohmann::json& gui, const nlohmann::json& params);

// 三种基建模式都先按游戏日判断是否执行，方案文件仅在命中后解析。
EntryDecision resolve_infrast(const nlohmann::json& entry, const nlohmann::json& calendar);
bool accepts_infrast(const nlohmann::json& locked, const nlohmann::json& entry);

// core InfrastTask::Mode::Custom；其余模式 core 忽略 filename / plan_index，不做校验。
inline constexpr long long kInfrastModeCustom = 10000;

struct InfrastPlanTarget {
    std::string id; // 规范化后的逻辑 ID
    std::string path; // UTF-8 绝对路径，仅供下发 core
    std::size_t plan_count = 0;
};

// 由 app 组合根注入（resources::InfrastPlanStore 适配）。失败时 code 写入稳定错误码：
// infrast_plan_not_found / infrast_plan_out_of_scope / invalid_infrast_plan。
using InfrastPlanResolver
    = std::function<std::optional<InfrastPlanTarget>(std::string_view filename, std::string& code)>;

struct InfrastParamFailure {
    std::string field; // params.filename / params.plan_index
    // missing_field / invalid_type / infrast_plan_not_found / infrast_plan_out_of_scope /
    // invalid_infrast_plan / infrast_plan_index_out_of_range
    std::string reason;
};

// 写入前：mode 为 Custom 时解析 filename（逻辑 ID 或受控目录内的旧绝对路径），
// 规范化回逻辑 ID，并校验 plan_index 落在 [0, plan_count)。
std::optional<InfrastParamFailure> normalize_infrast_params(nlohmann::json& params,
    const InfrastPlanResolver& resolver);

// 追加 / 热更新前：再次解析并把 filename 展开为绝对路径（core 只接受真实文件路径）。
std::optional<InfrastParamFailure> expand_infrast_params(nlohmann::json& params,
    const InfrastPlanResolver& resolver);

struct InfrastQueueFailure {
    std::size_t index = 0;
    InfrastParamFailure failure;
};

// 已规范化队列的逐条写入前校验（仅 Infrast 条目）。
std::optional<InfrastQueueFailure> normalize_infrast_queue(nlohmann::json& queue,
    const InfrastPlanResolver& resolver);

} // namespace maaweb::webui::tasks
