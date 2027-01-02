#pragma once

#include "tasks/entry_decision.h"
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json_fwd.hpp>

namespace maaweb::webui::tasks {

// 当前轮队列条目 ↔ core TaskId 的活动映射（运行中改参定位 + /api/status 进度）。
// status: pending / running / completed / error / stopped。
struct ActiveTaskInfo {
    std::size_t index = 0; // 配置队列原下标（含 disabled 跳过项）
    std::string type;
    std::int64_t task_id = 0;
    std::string status = "pending";
    std::optional<EntryDecision> decision;
    bool expedite_once = false; // 本轮一次性启用加急许可（Recruit）
    schedule::RecordIds record_ids;
};

struct RecordTarget {
    std::size_t index;
    std::string type;
    std::string client_type;
    schedule::RecordIds ids;

    auto operator<=>(const RecordTarget&) const = default;
};

// 运行跟踪者：在 drain 线程串行消费归一化事件，维护当前链、各链起止时间/
// 状态/错误与 completed 汇总；current_chain() 线程安全供 /api/status 读取。
// 后续 Start/Stop 状态机复用本读模型。
class TaskRunTracker {
public:
    // 消费 task_chain 生命周期事件和 completed，补全时长、空 stopped 的链及汇总。
    // 工具轮次补 run_source="tool"。归一化器直接返回 extra，不调用 observe。
    // 返回 false 表示拒绝该事件（如跨轮残留），调用方应停止分发。
    bool observe(std::string_view type, nlohmann::json& payload);

    // 当前运行中的任务链名；空闲/chain 间等待返回 nullopt。
    std::optional<std::string> current_chain() const;

    // 原子开启新一轮（在 core.start() 前调用；事件可能与 start 返回竞争，映射先就位）：
    // 清空上一轮的链状态/当前链/run 标志并写入新的下标 ↔ TaskId 映射。
    void register_active_tasks(std::vector<ActiveTaskInfo> tasks, bool tool = false,
        std::string_view client_type = { }, std::string_view core_mode = { });
    std::string tool_type() const;
    bool tool_run() const { return !tool_type().empty(); }

    // 清空活动映射（start 失败回滚 / stop / 运行结束）
    void clear_active_tasks();

    // 仅返回本轮队列中 pending/running 的映射，工具轮次返回 nullopt。
    // 热更新一次加锁取得同一活动任务的 ID、本轮决策与一次性开关。
    std::optional<ActiveTaskInfo> active_task(std::size_t index) const;

    // 仅匹配本轮正在执行的非工具链。无需复制本轮决策或访问配置。
    std::optional<RecordTarget> record_target(std::int64_t task_id, std::string_view chain) const;

    // 取 active_task(index) 的 ID。once 选中的禁用项也有映射，仍受本轮参数锁定约束。
    std::optional<std::int64_t> active_task_id(std::size_t index) const;

    // 本轮是否对该任务一次性启用了加急许可；非本轮任务返回 false。
    bool expedite_once(std::int64_t id) const;

    // 当前活动条目快照（/api/status.active_tasks；线程安全）
    std::vector<ActiveTaskInfo> active_tasks() const;

    // 清空全部运行态（停机/重新装配时使用）
    void reset();

private:
    struct ChainState {
        std::int64_t task_id = 0;
        std::string task_chain;
        std::string status; // running / completed / error / stopped
        std::int64_t started_ms = 0;
        std::optional<std::int64_t> duration_ms;
        std::optional<std::string> error_kind;
    };

    bool observe_task_chain(nlohmann::json& payload);
    bool observe_completed(nlohmann::json& payload);
    bool owns_task(std::int64_t task_id) const;
    void update_active_status(std::int64_t task_id, const std::string& status);
    std::optional<std::size_t> find_chain(std::int64_t task_id) const;

    mutable std::mutex mutex_;
    bool run_active_ = false;
    std::int64_t run_started_ms_ = 0;
    std::vector<ChainState> chains_;
    std::optional<std::size_t> current_;
    std::vector<ActiveTaskInfo> active_tasks_;
    bool tool_ = false;
    std::string client_type_;
    std::string core_mode_;
};

} // namespace maaweb::webui::tasks
