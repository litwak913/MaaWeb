#pragma once

#include <cstddef>
#include <string>

#include <nlohmann/json_fwd.hpp>

namespace maaweb::webui::core {
class MaaCoreAdapter;
}

namespace maaweb::webui::tasks {

// POST /api/start 的队列编排结果（M3）：纯逻辑层不感知 HTTP 状态码，
// 由 app 组合根映射为稳定错误码。
enum class StartQueueError {
    None,
    TaskRunning, // core.running()
    NotConnected, // !core.connected()
    NoEnabledTasks, // 队列为空或全部 enabled=false
    AppendFailed, // 某条 append_task 返回 0（已回滚此前追加项）
    StartFailed, // 全部追加成功后 start() 拒绝（已回滚）
};

struct StartQueueResult {
    StartQueueError error = StartQueueError::None;
    // AppendFailed 时定位原队列条目（包含 disabled 跳过项的原下标）
    std::size_t index = 0;
    std::string type;
    // 实际受理的 enabled 条目数（含失败前的成功项；便于测试/日志）
    std::size_t appended = 0;

    bool ok() const { return error == StartQueueError::None; }
};

// 队列编排（002 M3）：校验前置于 app（队列须已经 validate_task_queue 规范化）。
// 顺序：
//   未运行 + 已连接 → 至少一个 enabled 条目 → 清空空闲残留队列
//   → 按序跳过 disabled 并 append_task → start()
// append/start 失败时调用 clear_tasks() 回滚，保证 core 侧不残留半套待跑任务。
StartQueueResult start_task_queue(core::MaaCoreAdapter& core_adapter,
    const nlohmann::json& normalized_queue);

} // namespace maaweb::webui::tasks
