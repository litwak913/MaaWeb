#pragma once

#include "schedule/records.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace maaweb::webui::tasks {

// 启动时冻结一次。overrides 只含下发给 core 的参数，locked 保存复核所需的原始输入。
struct EntryDecision {
    std::string skip; // 非空时不追加，值为稳定的日志 kind
    std::string level = "info";
    nlohmann::json overrides = nlohmann::json::object();
    // locked.params 保存门控前的布尔值（null 表示缺省），locked.fight / infrast 保存选关、排班等输入。
    nlohmann::json locked = nlohmann::json::object();
    std::optional<std::int64_t> next_due_at; // Unix 毫秒
    std::optional<std::int64_t> next_change_at;
    std::string note;
    std::string warning; // 继续执行但须在启动时发布的告警 kind，预览不发事件

    bool accepts(const nlohmann::json& entry) const;
    void apply(nlohmann::json& params) const;
};

using EntryDecisions = std::map<std::size_t, EntryDecision>;

// AllEnabled = 全部启用项，Once = 仅 index（忽略 enabled），FromHere = index 起启用项。
enum class StartSelectionKind {
    AllEnabled,
    Once,
    FromHere,
};

struct StartSelection {
    StartSelectionKind kind = StartSelectionKind::AllEnabled;
    std::size_t index = 0;
    bool tool = false; // 仅内部工具入口设置，临时任务无配置队列下标
    EntryDecisions decisions;
    std::set<std::size_t> recruit_expedite_once; // 本轮一次性加急许可，不落盘
    std::vector<schedule::RecordIds> record_ids; // 与决策使用同一配置快照，自动连接期间保持不变
};

bool in_start_selection(const nlohmann::json& queue, const StartSelection& selection, std::size_t index);

struct DecisionNeeds {
    bool catalog = false;
    bool depot = false;
    bool infrast = false; // 自定义方案可能需要读盘，先按周排班过滤
};

DecisionNeeds decision_needs(const nlohmann::json& queue, const StartSelection& selection);

// 仅使用规范化队列与传入的快照，按原下标返回选区内每一项的决策，不读取资源或修改配置。
// 无 Fight 时 catalog 只需游戏历字段 now、client_type 和 day_of_week。
EntryDecisions evaluate_selection(const nlohmann::json& queue, const StartSelection& selection,
    const nlohmann::json& catalog, const nlohmann::json& depot,
    const std::map<std::size_t, int>& stone_once = { });

} // namespace maaweb::webui::tasks
