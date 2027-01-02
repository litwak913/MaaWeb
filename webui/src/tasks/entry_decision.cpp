#include "tasks/entry_decision.h"

#include "tasks/fight.h"
#include "tasks/infrast.h"
#include "tasks/record_gates.h"

namespace maaweb::webui::tasks {
using Json = nlohmann::json;

bool EntryDecision::accepts(const Json& entry) const
{
    if (const auto fight = locked.find("fight"); fight != locked.end() && !accepts_fight(*fight, entry))
        return false;
    if (const auto infrast = locked.find("infrast"); infrast != locked.end() && !accepts_infrast(*infrast, entry))
        return false;
    if (const auto fields = locked.find("params"); fields != locked.end()) {
        const auto& params = entry.at("params");
        for (const auto& [key, value] : fields->items()) {
            if (params.value(key, Json(nullptr)) != value)
                return false;
        }
    } else if (entry.at("type") == "Award" && has_award_purchase_params(entry.at("params"))) {
        // 启动时商店和购买参数均未配置，禁止热更新绕过商店开关。
        return false;
    }
    return true;
}

void EntryDecision::apply(Json& params) const
{
    if (locked.contains("fight"))
        apply_fight_decision(*this, params);
    else
        params.update(overrides);
}

bool in_start_selection(const Json& queue, const StartSelection& selection, std::size_t index)
{
    if (index >= queue.size())
        return false;
    if (selection.kind == StartSelectionKind::Once)
        return index == selection.index;
    return (selection.kind == StartSelectionKind::AllEnabled || index >= selection.index)
        && queue.at(index).at("enabled").get<bool>();
}

DecisionNeeds decision_needs(const Json& queue, const StartSelection& selection)
{
    DecisionNeeds needs;
    for (std::size_t i = 0; i < queue.size(); ++i) {
        const auto& entry = queue.at(i);
        if (!in_start_selection(queue, selection, i))
            continue;
        if (entry.at("type") == "Fight") {
            needs.catalog = true;
            if (entry.contains("gui") && entry.at("gui").contains("fight")
                && entry.at("gui").at("fight").contains("inventory_target"))
                needs.depot = true;
        } else if (entry.at("type") == "Infrast" && is_custom_infrast(entry.at("params"))) {
            needs.infrast = true;
        }
    }
    return needs;
}

EntryDecisions evaluate_selection(const Json& queue, const StartSelection& selection,
    const Json& catalog, const Json& depot, const std::map<std::size_t, int>& stone_once)
{
    EntryDecisions decisions;
    for (std::size_t i = 0; i < queue.size(); ++i) {
        if (!in_start_selection(queue, selection, i))
            continue;
        const auto& entry = queue.at(i);
        if (entry.at("type") == "Fight") {
            const auto stone = stone_once.find(i);
            const auto run = resolve_fight(entry, catalog, depot, stone == stone_once.end() ? 0 : stone->second);
            decisions.emplace(i, run.decision(entry.at("params")));
        } else if (entry.at("type") == "Infrast") {
            decisions.emplace(i, resolve_infrast(entry, catalog));
        } else if (entry.at("type") == "Mall") {
            decisions.emplace(i, resolve_mall(entry, catalog));
        } else if (entry.at("type") == "Award") {
            decisions.emplace(i, resolve_award(entry, catalog));
        } else {
            decisions.try_emplace(i);
        }
    }
    return decisions;
}

} // namespace maaweb::webui::tasks
