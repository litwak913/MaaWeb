#include "tasks/record_gates.h"

#include "schedule/game_calendar.h"
#include "schedule/records.h"
#include "tasks/task_queue.h"

#include <algorithm>

namespace maaweb::webui::tasks {
using Json = nlohmann::json;
using schedule::RecordPeriod;

namespace {

    constexpr auto kRedTarget = "red_ticket_module_data_block";

    void gate(EntryDecision& decision, const Json& params, const char* key, bool value)
    {
        decision.overrides[key] = value;
        // 全部为可选布尔参数，null 区分原配置缺省与显式 false。
        decision.locked["params"][key] = params.value(key, Json(nullptr));
    }

    void note_completed(EntryDecision& decision, const char* name, const Json& period)
    {
        if (!decision.note.empty())
            decision.note += ", ";
        decision.note += std::string(name) + " completed (" + period.get<std::string>() + ")";
    }

} // namespace

bool has_award_purchase_params(const Json& params)
{
    const auto present = [&](const char* key) { return params.contains(key); };
    return present(kRedTarget) || std::ranges::any_of(schedule::kGreenTicketTargets, present)
        || std::ranges::any_of(schedule::kYellowTicketTargets, present);
}

EntryDecision resolve_mall(const Json& entry, const Json& calendar)
{
    EntryDecision decision;
    const auto switches = mall_gui_switches(entry);
    const auto& params = entry.at("params");
    const auto& records = schedule::task_records(entry);
    const auto daily = [&](const char* key, const char* flag, bool fallback) {
        if (!switches.at(flag))
            return;
        const auto it = records.find(key);
        const bool enabled = params.value(key, fallback);
        if (!enabled && it == records.end())
            return;
        const auto now = calendar.at("now").get<std::int64_t>();
        const auto& client = calendar.at("client_type").get_ref<const std::string&>();
        if (enabled)
            decision.next_due_at = schedule::next_yj_day_ms(now, client);
        if (it != records.end() && !schedule::record_due(*it, RecordPeriod::Day, now, client)) {
            gate(decision, params, key, false);
            if (enabled)
                note_completed(decision, key, it->at("yj_day"));
        }
    };
    daily("credit_fight", "credit_fight_once_a_day", false);
    daily("visit_friends", "visit_friends_once_a_day", true);
    return decision;
}

EntryDecision resolve_award(const Json& entry, const Json& calendar)
{
    EntryDecision decision;
    const auto switches = award_gui_switches(entry);
    const auto& params = entry.at("params");
    // 普通奖励任务保持空决策。原始 JSON 中的购买参数也必须服从 GUI 商店开关。
    const bool enabled = switches.at("green_ticket_store") || switches.at("yellow_ticket_store")
        || switches.at("red_ticket_store");
    if (!enabled && !has_award_purchase_params(params))
        return decision;
    const auto& records = schedule::task_records(entry);
    const auto due = [&](const char* name, const char* flag) {
        if (!switches.at(flag))
            return false;
        const auto now = calendar.at("now").get<std::int64_t>();
        const auto& client = calendar.at("client_type").get_ref<const std::string&>();
        if (!decision.next_due_at)
            decision.next_due_at = schedule::next_yj_month_ms(now, client);
        const auto it = records.find(name);
        if (it == records.end() || schedule::record_due(*it, RecordPeriod::Month, now, client))
            return true;
        note_completed(decision, name, it->at("yj_month"));
        return false;
    };
    const bool green = due("green", "green_ticket_store") && switches.at("green_ticket_floor1");
    const bool yellow = due("yellow", "yellow_ticket_store");
    const bool red = due("red", "red_ticket_store");
    for (const auto* key : schedule::kGreenTicketTargets)
        gate(decision, params, key, green && switches.at(key));
    for (const auto* key : schedule::kYellowTicketTargets)
        gate(decision, params, key, yellow && switches.at(key));
    gate(decision, params, kRedTarget, red);
    return decision;
}

} // namespace maaweb::webui::tasks
