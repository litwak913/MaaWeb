#pragma once

#include "core/maa_core_adapter.h"

#include "tasks/fight.h"
#include "tasks/infrast.h"
#include <cstddef>
#include <map>
#include <set>
#include <string>
#include <string_view>

#include <nlohmann/json_fwd.hpp>

namespace maaweb::webui::tasks {

class TaskRunTracker;

// HTTP 启动响应与自动连接后的 start_failed 事件共用队列错误码。
enum class StartQueueError {
    None,
    TaskRunning, // core.running()
    NotConnected, // !core.connected()
    NoEnabledTasks, // 队列为空或全部 enabled=false
    AppendFailed, // 某条 append_task 返回 0（已回滚此前追加项）
    StartFailed, // 启动前清空失败或 start() 拒绝
    IndexOutOfRange, // Once/FromHere 指定的队列下标越界
    InfrastPlanUnavailable, // 自定义基建方案在追加前无法解析为受控目录内的绝对路径
    UnknownTaskType, // 选区内含未在注册表登记的任务类型（不能追加到 core）
};

const char* start_queue_error_code(StartQueueError error);

// 本轮选取范围（对齐 WPF RunOnce / RunTasksFromHere）：
// AllEnabled = 全部 enabled 条目；Once = 仅 index（忽略 enabled）；FromHere = index 起 enabled 条目
enum class StartSelectionKind {
    AllEnabled,
    Once,
    FromHere,
};

struct StartSelection {
    StartSelectionKind kind = StartSelectionKind::AllEnabled;
    std::size_t index = 0;
    bool tool = false; // 仅内部工具入口设置；临时任务无配置队列下标
    std::map<std::size_t, FightRun> fights;
    // 本轮一次性启用加急许可的 Recruit 条目下标（不落盘，对齐上游 UseExpedited）。
    std::set<std::size_t> recruit_expedite_once;
};

struct StartQueueResult {
    StartQueueError error = StartQueueError::None;
    // 越界时返回请求下标，追加失败与未知类型时返回原队列下标与类型。
    std::size_t index = 0;
    std::string type;

    bool ok() const { return error == StartQueueError::None; }
    nlohmann::json error_params() const;
};

bool in_start_selection(const nlohmann::json& queue, const StartSelection& selection, std::size_t index);

// 选区校验（不触碰 core）：队列须已经 validate_task_queue 规范化。
// 返回 None / NoEnabledTasks / IndexOutOfRange / UnknownTaskType（其余错误不会出现）。
// /api/start 先校验选区再决定是否自动连接，避免无任务时白连设备。
StartQueueResult validate_start_selection(const nlohmann::json& normalized_queue,
    const StartSelection& selection);

// 队列编排：调用方须先用 validate_task_queue 规范化队列。
// 顺序：
//   未运行 + 已连接 → 选区有效 → 清空空闲残留队列 → 按序 append_task → start()
// 每条 params 追加前按 client_type 注入/覆盖派生字段（client_type/server）。
// 自定义基建方案在追加前把逻辑 ID 展开为受控目录内的绝对路径并复核 plan_index。
// append/start 失败时调用 clear_tasks() 回滚，保证 core 侧不残留半套待跑任务。
// 在 start() 前登记 active 映射（事件可能早于 start 返回），启动失败时清理。
StartQueueResult start_task_queue(core::MaaCoreAdapter& core_adapter,
    const nlohmann::json& normalized_queue, TaskRunTracker& tracker,
    const StartSelection& selection, const TaskContext& context,
    const InfrastPlanResolver& infrast = { });
// 兼容旧调用：非 PC 连接。
StartQueueResult start_task_queue(core::MaaCoreAdapter& core_adapter,
    const nlohmann::json& normalized_queue, TaskRunTracker& tracker,
    const StartSelection& selection, std::string_view client_type,
    const InfrastPlanResolver& infrast = { });

} // namespace maaweb::webui::tasks
