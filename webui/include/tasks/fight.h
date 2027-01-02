#pragma once

#include "tasks/entry_decision.h"
#include "tasks/task_registry.h"

namespace maaweb::webui::tasks {

ParamFailure normalize_fight(nlohmann::json& params, nlohmann::json& gui);

// 冻结本轮的选关、库存和时效判断，改参和回滚不重新读取资源。
struct FightRun {
    std::string skip;
    std::string stage;
    int activity_days = 0;
    int stone_once = 0;
    std::optional<std::int64_t> next_due_at;
    nlohmann::json drops;
    nlohmann::json locked;
    EntryDecision decision(const nlohmann::json& params) const;
    bool accepts(const nlohmann::json& entry) const;
    void apply(nlohmann::json& params) const;
};

bool accepts_fight(const nlohmann::json& locked, const nlohmann::json& entry);
void apply_fight_decision(const EntryDecision& decision, nlohmann::json& params);

FightRun resolve_fight(const nlohmann::json& entry, const nlohmann::json& catalog,
    const nlohmann::json& depot, int stone_once = 0);

} // namespace maaweb::webui::tasks
