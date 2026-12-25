#pragma once

#include "core/maa_core_adapter.h"

#include <cstddef>
#include <string>
#include <vector>

#include <nlohmann/json_fwd.hpp>

namespace maaweb::webui::tasks {

class TaskRunTracker;

// POST /api/start 的队列编排结果（M3）：纯逻辑层不感知 HTTP 状态码，
// 由 app 组合根映射为稳定错误码。
enum class StartQueueError {
    None,
    TaskRunning, // core.running()
    NotConnected, // !core.connected()
    NoEnabledTasks, // 队列为空或全部 enabled=false
    AppendFailed, // 某条 append_task 返回 0（已回滚此前追加项）
    StartFailed, // 全部追加成功后 start() 拒绝（已回滚）
    IndexOutOfRange, // Once/FromHere 指定的队列下标越界
};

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
};

// 本轮成功追加到 core 的条目：队列原下标（含 disabled 跳过项）↔ core TaskId。
// 运行中改参把 params 下发到对应 TaskId；disabled 条目不在列表内。
struct AppendedTask {
    std::size_t index = 0;
    std::string type;
    core::TaskId task_id = core::kInvalidTaskId;
};

struct StartQueueResult {
    StartQueueError error = StartQueueError::None;
    // AppendFailed 时定位原队列条目（包含 disabled 跳过项的原下标）
    std::size_t index = 0;
    std::string type;
    // 实际受理的 enabled 条目数（含失败前的成功项；便于测试/日志）
    std::size_t appended = 0;
    // 仅成功 start() 时保留；失败/回滚后为空
    std::vector<AppendedTask> tasks;

    bool ok() const { return error == StartQueueError::None; }
};

// 选区校验（不触碰 core）：队列须已经 validate_task_queue 规范化。
// 返回 None / NoEnabledTasks / IndexOutOfRange（其余错误不会出现）。
// /api/start 先校验选区再决定是否自动连接，避免无任务时白连设备。
StartQueueResult validate_start_selection(const nlohmann::json& normalized_queue,
    StartSelection selection);

// 队列编排（002 M3；013 S1 增全局客户端类型派生注入）：校验前置于 app
// （队列须已经 validate_task_queue 规范化）。
// 顺序：
//   未运行 + 已连接 → 至少一个 enabled 条目 → 清空空闲残留队列
//   → 按序跳过 disabled 并 append_task → start()
// 每条 params 追加前按 client_type 注入/覆盖派生字段（client_type/server）。
// append/start 失败时调用 clear_tasks() 回滚，保证 core 侧不残留半套待跑任务。
// tracker 非空时在 start() 前登记 active 映射（事件可能早于 start 返回），
// 任一步失败同步清理，避免残留下标映射。
StartQueueResult start_task_queue(core::MaaCoreAdapter& core_adapter,
    const nlohmann::json& normalized_queue, TaskRunTracker* tracker = nullptr,
    StartSelection selection = {},
    std::string_view client_type = "Official");

} // namespace maaweb::webui::tasks
