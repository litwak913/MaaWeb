#pragma once

#include "tasks/task_registry.h"

namespace maaweb::webui::tasks {

ParamFailure normalize_fight(nlohmann::json& params, nlohmann::json& gui);

// 冻结本轮的选关、库存和时效判断，改参和回滚不重新读取资源。
struct FightRun {
    std::string skip;
    std::string stage;
    int activity_days = 0;
    int stone_once = 0;
    nlohmann::json drops;
    nlohmann::json locked;
    bool accepts(const nlohmann::json& entry) const;
    void apply(nlohmann::json& params) const;
};

FightRun resolve_fight(const nlohmann::json& entry, const nlohmann::json& catalog,
    const nlohmann::json& depot, int stone_once = 0);

} // namespace maaweb::webui::tasks
