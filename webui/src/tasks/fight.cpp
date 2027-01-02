#include "tasks/fight.h"

#include "resources/stage_catalog.h"
#include "schedule/game_calendar.h"

#include <algorithm>
#include <chrono>
#include <climits>
#include <regex>

namespace maaweb::webui::tasks {
using Json = nlohmann::json;

namespace {
    constexpr std::string_view switches[] = {
        "use_optional_stage", "is_stage_manually", "hide_unavailable_stage",
        "use_weekly_schedule", "use_custom_annihilation", "hide_series",
        "allow_use_stone_save", "use_expire_medicine_for_activity"
    };

    bool in_range(const Json& value, int lo, int hi)
    {
        return value.is_number_integer() && value >= lo && value <= hi;
    }

    bool annihilation(const Json& value)
    {
        return value == "Annihilation" || value == "Chernobog@Annihilation"
            || value == "LungmenOutskirts@Annihilation" || value == "LungmenDowntown@Annihilation";
    }

    Json settings(const Json& entry)
    {
        return entry.value("gui", Json::object()).value("fight", Json::object());
    }

    Json locked_fields(const Json& entry, bool once)
    {
        const auto gui = settings(entry);
        const auto& params = entry.at("params");
        Json result = { { "stage", params.value("stage", "") } };
        for (auto key : { "stage_plan", "use_optional_stage", "stage_reset_mode",
                 "is_stage_manually", "use_weekly_schedule", "weekly_schedule", "use_expire_medicine_for_activity",
                 "use_custom_annihilation", "annihilation_stage", "inventory_target" }) {
            if (gui.contains(key))
                result[key] = gui.at(key);
        }
        if (once) {
            result["stone"] = params.value("stone", 0);
            result["medicine"] = params.value("medicine", 0);
            result["allow_use_stone_save"] = gui.value("allow_use_stone_save", false);
        }
        return result;
    }

    // 从明天开始计算，若仅勾选今天，则下一次命中是下周同一天。
    std::optional<std::int64_t> next_weekly_day(const Json& weekdays, int today, const Json& catalog)
    {
        using namespace std::chrono;
        if (weekdays.empty() || !catalog.contains("now"))
            return std::nullopt;
        const auto tomorrow = schedule::next_yj_day_ms(
            catalog.at("now").get<std::int64_t>(), catalog.value("client_type", "Official"));
        for (int offset = 0; offset < 7; ++offset) {
            const int day = (today + offset) % 7 + 1;
            if (std::find(weekdays.begin(), weekdays.end(), day) != weekdays.end())
                return tomorrow + duration_cast<milliseconds>(days { offset }).count();
        }
        return std::nullopt;
    }

    std::string upper(std::string s)
    {
        for (char& c : s) {
            if (c >= 'a' && c <= 'z')
                c -= 'a' - 'A';
        }
        return s;
    }

    // 手输的编号资源关复用系列开放日，活动关按前缀复用开放窗口。
    std::optional<std::string> open_stage(std::string value, const Json& rows, bool reset)
    {
        if (value.empty() || annihilation(value))
            return value;
        const auto code = upper(value);
        static const std::regex resource("((CE|LS)-[1-6]|(CA|AP|SK)-[1-5])");
        static const std::regex story("[A-Z]{2}-[0-9]{1,2}");
        static const std::regex reopen("SSREOPEN-[A-Z]{2}");
        const bool numbered = std::regex_match(code, resource);
        const bool is_reopen = std::regex_match(code, reopen);
        const bool activity = !numbered && (is_reopen || std::regex_match(code, story));
        const auto prefix = is_reopen ? code.substr(9) : code.substr(0, 2);
        bool prefix_open = false;
        for (const auto& row : rows) {
            const auto name = row.at("value").get<std::string>();
            const auto key = upper(name);
            if (key == code || (numbered && key == prefix)) {
                if (row.at("status") == "open")
                    return numbered ? code : name;
                if (reset && row.at("status") == "expired")
                    return std::string();
                return std::nullopt;
            }
            if (activity && row.at("activity_id").is_string() && row.at("status") == "open"
                && (key.starts_with(prefix + "-") || key == "SSREOPEN-" + prefix)) {
                prefix_open = true;
            }
        }
        if (!activity)
            return value;
        if (!prefix_open)
            return std::nullopt;
        return is_reopen ? "SSReopen-" + prefix : code;
    }
} // namespace

ParamFailure normalize_fight(Json& params, Json& gui)
{
    Json fight = gui.value("fight", Json::object());
    if (!fight.is_object())
        return { false, "gui.fight", "invalid_type" };
    for (const auto key : switches) {
        params.erase(std::string(key));
        if (fight.contains(key) && !fight.at(key).is_boolean())
            return { false, "gui.fight." + std::string(key), "invalid_type" };
    }
    for (const auto key : { "gui", "before_stone_medicine", "stage_plan", "weekly_schedule", "inventory_target",
             "stage_reset_mode", "annihilation_stage", "disabled_drop", "StagePlan", "IsStageManually", "UseOptionalStage",
             "UseCustomAnnihilation", "AnnihilationStage", "StageResetMode", "UseWeeklySchedule",
             "WeeklySchedule", "UseStoneAllowSave", "AllowUseStoneSave", "HideSeries", "HideUnavailableStage",
             "UseExpiringMedicine", "MedicineExpireDays", "UseExpireMedicineForActivity", "UseMedicine",
             "MedicineCount", "UseStone", "StoneCount", "EnableTimesLimit", "TimesLimit",
             "EnableTargetDrop", "DropId", "DropCount", "IsInventoryTarget" })
        params.erase(key);
    if (fight.contains("stage_reset_mode") && fight["stage_reset_mode"] != "current"
        && fight["stage_reset_mode"] != "ignore")
        return { false, "gui.fight.stage_reset_mode", "invalid_field" };
    if (fight.contains("annihilation_stage") && !annihilation(fight["annihilation_stage"]))
        return { false, "gui.fight.annihilation_stage", "invalid_field" };
    if (const auto days = fight.find("weekly_schedule"); days != fight.end()) {
        if (!days->is_array() || !std::ranges::all_of(*days, [](const Json& d) { return in_range(d, 1, 7); }))
            return { false, "gui.fight.weekly_schedule", "invalid_field" };
    }
    const bool manual = fight.value("is_stage_manually", false);
    if (params.contains("stage") && !manual)
        params["stage"] = resources::migrate_legacy_resource_stage(params.at("stage").get<std::string>());
    if (auto plan = fight.find("stage_plan"); plan != fight.end()) {
        if (!plan->is_array() || plan->empty())
            return { false, "gui.fight.stage_plan", "invalid_field" };
        for (auto& stage : *plan) {
            if (!stage.is_string())
                return { false, "gui.fight.stage_plan", "invalid_type" };
            if (!manual)
                stage = resources::migrate_legacy_resource_stage(stage.get<std::string>());
        }
        if (params.contains("stage"))
            plan->front() = params.at("stage");
        else
            params["stage"] = plan->front();
    }
    for (const std::string name : { "medicine", "stone", "times", "medicine_expire_days" }) {
        const auto key = "disabled_" + name;
        params.erase(key);
        if (fight.contains(key) && !in_range(fight[key], 0, INT_MAX))
            return { false, "gui.fight." + key, "invalid_range" };
    }
    if (params.contains("expiring_medicine") && params["expiring_medicine"].is_number_integer()) {
        if (!params.contains("medicine_expire_days"))
            params["medicine_expire_days"] = params["expiring_medicine"] == 0 ? 0 : 2;
        params.erase("expiring_medicine");
    }
    if (fight.contains("before_stone_medicine") && !in_range(fight["before_stone_medicine"], 0, INT_MAX))
        return { false, "gui.fight.before_stone_medicine", "invalid_range" };
    if (params.value("stone", 0) > 0 && fight.contains("allow_use_stone_save")
        && !fight.at("allow_use_stone_save").get<bool>())
        return { false, "params.stone", "invalid_field" };
    if (params.value("stone", 0) > 0 && !fight.contains("allow_use_stone_save"))
        fight["allow_use_stone_save"] = true;
    if (params.value("stone", 0) == 0)
        fight.erase("before_stone_medicine");
    for (const std::string name : { "medicine", "stone", "times", "medicine_expire_days" }) {
        const auto key = "disabled_" + name;
        if (params.contains(name) && params.at(name) != (name == "times" ? INT_MAX : 0)
            && !(name == "medicine" && fight.contains("before_stone_medicine")))
            fight.erase(key);
    }
    if (params.contains("drops") && !params.at("drops").empty()) {
        for (const auto& [key, value] : params.at("drops").items()) {
            if (key.empty() || !in_range(value, 1, INT_MAX))
                return { false, "params.drops", "invalid_range" };
        }
        fight.erase("inventory_target");
        fight.erase("disabled_drop");
    }
    for (const auto key : { "inventory_target", "disabled_drop" }) {
        if (!fight.contains(key))
            continue;
        const auto& drop = fight.at(key);
        if (!drop.contains("id") || !drop.at("id").is_string() || drop.at("id") == ""
            || !drop.contains("count") || !in_range(drop.at("count"), 1, INT_MAX)
            || (drop.contains("inventory") && !drop.at("inventory").is_boolean()))
            return { false, std::string("gui.fight.") + key, "invalid_field" };
    }
    if (fight.empty())
        gui.erase("fight");
    else
        gui["fight"] = std::move(fight);
    return { };
}

FightRun resolve_fight(const Json& entry, const Json& catalog, const Json& depot, int stone_once)
{
    FightRun run;
    run.locked = locked_fields(entry, stone_once > 0);
    run.stone_once = stone_once;
    const auto gui = settings(entry);
    const auto& params = entry.at("params");
    const int day = catalog.at("day_of_week");
    if (gui.value("use_weekly_schedule", false) && gui.contains("weekly_schedule")) {
        const auto& days = gui.at("weekly_schedule");
        run.next_due_at = next_weekly_day(days, day, catalog);
        if (std::find(days.begin(), days.end(), day) == days.end()) {
            run.skip = "fight_skipped_weekly_schedule";
            return run;
        }
    }
    auto plan = Json::array({ params.value("stage", "") });
    if (gui.value("use_optional_stage", false) && gui.contains("stage_plan"))
        plan = gui.at("stage_plan");
    const bool reset = !gui.value("is_stage_manually", false) && gui.value("stage_reset_mode", "ignore") == "current";
    std::optional<std::string> selected;
    for (const auto& value : plan) {
        selected = open_stage(value.get<std::string>(), catalog.at("stages"), reset);
        if (selected)
            break;
    }
    if (!selected) {
        run.skip = "fight_skipped_no_open_stage";
        return run;
    }
    run.stage = *selected;
    if (run.stage == "Annihilation" && gui.value("use_custom_annihilation", false))
        run.stage = gui.value("annihilation_stage", "Annihilation");
    for (const auto& activity : catalog.at("activities")) {
        if (activity.at("status") != "open")
            continue;
        const auto remaining = activity.at("expire_at").get<std::int64_t>() - catalog.at("now").get<std::int64_t>();
        if (gui.value("use_expire_medicine_for_activity", false) && remaining > 0 && remaining < std::int64_t { 48 } * 3600000)
            run.activity_days = 8 - day;
        break;
    }
    if (gui.contains("inventory_target")) {
        const auto& target = gui.at("inventory_target");
        const auto id = target.at("id").get<std::string>();
        if (!depot.is_object() || !depot.value("available", false))
            run.skip = "fight_inventory_unavailable";
        else {
            const int quantity = target.at("count").get<int>() - depot.at("items").value(id, 0);
            if (quantity <= 0)
                run.skip = "fight_inventory_enough";
            else
                run.drops = { { id, quantity } };
        }
    }
    return run;
}

bool accepts_fight(const Json& locked, const Json& entry)
{
    return locked == locked_fields(entry, locked.contains("stone"));
}

bool FightRun::accepts(const Json& entry) const
{
    return accepts_fight(locked, entry);
}

EntryDecision FightRun::decision(const Json& params) const
{
    EntryDecision result;
    result.skip = skip;
    result.next_due_at = next_due_at;
    if (skip == "fight_inventory_unavailable")
        result.level = "warning";
    if (!skip.empty())
        return result;

    result.locked["fight"] = locked;
    auto& overrides = result.overrides;
    // 空串只在需要清掉原主关时覆盖，保持缺席与显式空串在热更新时可互换。
    if (!stage.empty() || !params.value("stage", "").empty())
        overrides["stage"] = stage;
    if (!drops.is_null())
        overrides["drops"] = drops;
    if (stone_once > 0) {
        overrides["stone"] = stone_once;
        overrides["medicine"] = 999;
    }
    if (activity_days > 0) {
        result.locked["activity_days"] = activity_days;
        overrides["medicine_expire_days"] = std::max(activity_days, params.value("medicine_expire_days", 0));
    }
    return result;
}

void apply_fight_decision(const EntryDecision& decision, Json& params)
{
    // 普通临期药天数仍可热更新。活动下限来自启动时的快照，不能用首次下发的较大值代替。
    const int days = decision.locked.value("activity_days", 0);
    const int expiry = days > 0 ? std::max(days, params.value("medicine_expire_days", 0)) : 0;
    params.update(decision.overrides);
    if (days > 0)
        params["medicine_expire_days"] = expiry;
}

void FightRun::apply(Json& params) const
{
    decision(params).apply(params);
}

} // namespace maaweb::webui::tasks
