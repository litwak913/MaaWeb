#pragma once

#include "core/maa_core_adapter.h"
#include "tasks/fight.h"
#include "tasks/infrast.h"
#include "tasks/task_queue.h"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json.hpp>

namespace maaweb::webui::tasks {

class TaskRunTracker;

// 已存队列读取和运行中改参的领域错误；由 HTTP 层映射为稳定错误码与状态码。
struct QueueControlError {
    enum class Kind {
        InvalidQueue, // task_queue 非数组（当前配置损坏）
        InvalidEntry, // 当前配置的队列条目校验失败
        StructureLocked, // 运行中不可修改队列结构
        TaskParamsRejected, // core 拒绝参数热更新
        InfrastPlan, // 自定义基建方案无法解析为受控目录内的绝对路径
    };

    Kind kind = Kind::InvalidQueue;
    std::size_t index = 0;
    std::string field;
    std::string reason;
    std::string type;
};

// 从配置快照读取并规范化 task_queue；缺席或 null 视为空队列。
// 未在注册表登记的任务类型原样保留（不算队列损坏），经 unknown 上报；
// unknown 为空指针表示调用方不关心。
std::optional<QueueControlError> normalized_current_queue(const nlohmann::json& doc,
    nlohmann::json& out, std::vector<UnknownTaskEntry>* unknown = nullptr);

// 单次请求内持有 runtime_mutex。仅在落盘成功后 commit，提前退出时逆序恢复已下发项。
class LiveParamUpdates {
public:
    LiveParamUpdates() = default;
    ~LiveParamUpdates();
    LiveParamUpdates(const LiveParamUpdates&) = delete;
    LiveParamUpdates& operator=(const LiveParamUpdates&) = delete;

    // 调用方已确认 core 运行中。单条即使参数未变也下发；批量只下发变化项。
    // 自定义基建方案在下发前展开为绝对路径；解析失败时不下发、不落盘。
    std::optional<QueueControlError> apply_one(core::MaaCoreAdapter& adapter,
        const TaskRunTracker& tracker, std::size_t index, const nlohmann::json& entry,
        nlohmann::json old_params, const TaskContext& context,
        const InfrastPlanResolver& infrast = { }, const nlohmann::json* old_gui = nullptr);
    std::optional<QueueControlError> apply_changes(core::MaaCoreAdapter& adapter,
        const TaskRunTracker& tracker, const nlohmann::json& current_doc,
        const nlohmann::json& incoming_queue, const TaskContext& context,
        const InfrastPlanResolver& infrast = { });
    // 兼容旧调用：非 PC 连接。
    std::optional<QueueControlError> apply_one(core::MaaCoreAdapter& adapter,
        const TaskRunTracker& tracker, std::size_t index, const nlohmann::json& entry,
        nlohmann::json old_params, std::string_view client_type,
        const InfrastPlanResolver& infrast = { });
    std::optional<QueueControlError> apply_changes(core::MaaCoreAdapter& adapter,
        const TaskRunTracker& tracker, const nlohmann::json& current_doc,
        const nlohmann::json& incoming_queue, std::string_view client_type,
        const InfrastPlanResolver& infrast = { });

    std::vector<std::size_t> commit();

private:
    struct Target {
        bool live = false;
        core::TaskId task_id = core::kInvalidTaskId;
        std::optional<FightRun> fight;
        bool expedite_once = false;
    };
    struct Snapshot {
        core::MaaCoreAdapter& adapter;
        std::size_t index;
        core::TaskId task_id;
        nlohmann::json params;
    };
    static std::optional<QueueControlError> resolve_target(const TaskRunTracker& tracker,
        std::size_t index, const nlohmann::json& entry, Target& target);
    std::optional<QueueControlError> dispatch(core::MaaCoreAdapter& adapter, std::size_t index,
        const nlohmann::json& entry, nlohmann::json old_params, const TaskContext& context,
        Target target, const InfrastPlanResolver& infrast, const nlohmann::json* old_gui);
    std::vector<Snapshot> snapshots_;
};

} // namespace maaweb::webui::tasks
