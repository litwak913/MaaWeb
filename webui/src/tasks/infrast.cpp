#include "tasks/infrast.h"

#include "schedule/rule.h"

#include <algorithm>
#include <format>
#include <set>
#include <utility>

namespace maaweb::webui::tasks {

namespace {

    using Json = nlohmann::json;

    Json locked_fields(const Json& entry)
    {
        auto fields = Json::object();
        if (!entry.contains("gui") || !entry.at("gui").contains("infrast"))
            return fields;
        const auto& gui = entry.at("gui").at("infrast");
        for (const auto* key : { "use_weekly_schedule", "weekly_schedule" }) {
            if (gui.contains(key))
                fields[key] = gui.at(key);
        }
        if (infrast_plan_auto(entry)) {
            // 连同旧配置中下标的有无一并冻结，不能通过热更新改回手动选择。
            const auto& params = entry.at("params");
            fields["plan_auto"] = true;
            fields["filename"] = params.value("filename", "");
            if (params.contains("plan_index"))
                fields["plan_index"] = params.at("plan_index");
        }
        return fields;
    }

    ParamFailure normalize_rooms(Json& infrast, const Json& params)
    {
        const auto rooms = infrast.find("rooms");
        if (rooms == infrast.end()) {
            return { };
        }
        if (!rooms->is_array()) {
            return { false, "gui.infrast.rooms", "invalid_type" };
        }
        std::set<std::string_view> seen;
        Json enabled = Json::array();
        for (const auto& item : *rooms) {
            const auto room = item.find("room");
            const auto on = item.find("enabled");
            if (room == item.end() || !room->is_string() || on == item.end() || !on->is_boolean()) {
                return { false, "gui.infrast.rooms", "invalid_type" };
            }
            const auto& name = room->get_ref<const std::string&>();
            if (name.empty() || !seen.insert(name).second) {
                return { false, "gui.infrast.rooms", "invalid_field" };
            }
            if (on->get<bool>()) {
                enabled.push_back(*room);
            }
        }
        // 与前端 storedConsistent 一致，必须含全部已知房间，允许保留新增设施。
        constexpr std::string_view required[] = { "Power", "Office", "Control", "Mfg", "Trade",
            "Reception", "Recycle", "Dorm", "Processing", "Training", "AssistantChange" };
        if (!std::ranges::all_of(required, [&](auto name) { return seen.contains(name); })) {
            return { false, "gui.infrast.rooms", "invalid_field" };
        }
        if (enabled != params.at("facility")) {
            infrast.erase(rooms);
        }
        return { };
    }

    std::optional<InfrastParamFailure> resolve_params(const Json& params,
        const InfrastPlanResolver& resolver, bool plan_auto, InfrastPlanTarget& out)
    {
        const auto filename = params.find("filename");
        if (filename == params.end() || !filename->is_string()
            || filename->get_ref<const std::string&>().empty()) {
            return InfrastParamFailure { "params.filename", "missing_field" };
        }
        std::string code;
        auto target = resolver ? resolver(filename->get_ref<const std::string&>(), code)
                               : std::nullopt;
        if (!target) {
            return InfrastParamFailure { "params.filename",
                code.empty() ? std::string("infrast_plan_not_found") : std::move(code) };
        }
        long long plan_index = 0;
        if (const auto index = params.find("plan_index"); index != params.end()) {
            if (!index->is_number_integer()) {
                return InfrastParamFailure { "params.plan_index", "invalid_type" };
            }
            plan_index = index->get<long long>();
        }
        if (!plan_auto && (plan_index < 0 || static_cast<std::size_t>(plan_index) >= target->plan_count)) {
            return InfrastParamFailure { "params.plan_index", "infrast_plan_index_out_of_range" };
        }
        out = std::move(*target);
        return std::nullopt;
    }

    // 方案目录已校验并归一为 HH:mm。
    int wall_minute(std::string_view hhmm)
    {
        const int hours = (hhmm[0] - '0') * 10 + (hhmm[1] - '0');
        const int minutes = (hhmm[3] - '0') * 10 + (hhmm[4] - '0');
        return hours * 60 + minutes;
    }

    void pick_period(const InfrastPlanTarget& target, std::int64_t now_ms, EntryDecision& decision)
    {
        const int now = schedule::local_minute(now_ms);
        schedule::LocalMinutes starts;
        std::size_t index = 0;
        const resources::InfrastPlanPeriod* match = nullptr;
        // 重叠时按文件顺序首个命中。后续时段仍参与下一起点的计算。
        for (const auto& plan : target.plans) {
            for (const auto& period : plan.period) {
                const int start = wall_minute(period.start);
                starts.set(start);
                if (!match && start <= now && now <= wall_minute(period.end)) {
                    index = plan.index;
                    match = &period;
                }
            }
        }
        decision.overrides["plan_index"] = index;
        decision.next_change_at = schedule::next_local_minute_ms(now_ms, starts);
        const auto& name = target.plans.at(index).name;
        decision.note = name && !name->empty() ? *name : std::format("Plan {}", static_cast<char>('A' + index % 26));
        if (match) {
            decision.note += std::format(" · {}–{}", match->start, match->end);
        } else {
            decision.level = "warning";
            decision.warning = "infrast_plan_fallback";
        }
    }

} // namespace

bool is_custom_infrast(const Json& params)
{
    // 与描述符的枚举比较一致，JSON 的 10000.0 和 10000 表示同一模式。
    const auto mode = params.find("mode");
    return mode != params.end() && *mode == kInfrastModeCustom;
}

bool infrast_plan_auto(const Json& entry)
{
    return is_custom_infrast(entry.at("params")) && entry.contains("gui")
        && entry.at("gui").contains("infrast") && entry.at("gui").at("infrast").value("plan_auto", false);
}

ParamFailure normalize_infrast_gui(Json& gui, const Json& params)
{
    const auto infrast = gui.find("infrast");
    if (infrast == gui.end()) {
        return { };
    }
    if (!infrast->is_object()) {
        return { false, "gui.infrast", "invalid_type" };
    }
    for (const auto* key : { "use_weekly_schedule", "plan_auto" }) {
        if (const auto flag = infrast->find(key); flag != infrast->end() && !flag->is_boolean()) {
            return { false, std::string("gui.infrast.") + key, "invalid_type" };
        }
    }
    if (const auto days = infrast->find("weekly_schedule");
        days != infrast->end() && !schedule::valid_weekly_schedule(*days)) {
        return { false, "gui.infrast.weekly_schedule", "invalid_field" };
    }
    if (auto result = normalize_rooms(*infrast, params); !result.ok) {
        return result;
    }
    if (infrast->empty()) {
        gui.erase(infrast);
    }
    return { };
}

EntryDecision resolve_infrast(const Json& entry, const Json& calendar)
{
    EntryDecision decision;
    auto fields = locked_fields(entry);
    if (fields.value("use_weekly_schedule", false)) {
        static const Json every_day = { 1, 2, 3, 4, 5, 6, 7 };
        const auto& days = fields.contains("weekly_schedule") ? fields.at("weekly_schedule") : every_day;
        const auto gate = schedule::weekly_gate(days, calendar);
        decision.next_due_at = gate.next_due_at;
        if (!gate.run) {
            decision.skip = "infrast_skipped_weekly_schedule";
            return decision;
        }
    }
    decision.locked["infrast"] = std::move(fields);
    return decision;
}

bool accepts_infrast(const Json& locked, const Json& entry)
{
    return locked == locked_fields(entry);
}

std::optional<InfrastParamFailure> normalize_infrast_params(nlohmann::json& params,
    const InfrastPlanResolver& resolver, bool plan_auto)
{
    if (!is_custom_infrast(params)) {
        return std::nullopt;
    }
    InfrastPlanTarget target;
    if (auto failure = resolve_params(params, resolver, plan_auto, target))
        return failure;
    params["filename"] = std::move(target.id);
    return std::nullopt;
}

std::optional<InfrastParamFailure> prepare_infrast_plan(const Json& entry, std::int64_t now_ms,
    const InfrastPlanResolver& resolver, EntryDecision& decision)
{
    const auto& params = entry.at("params");
    if (!decision.skip.empty() || !is_custom_infrast(params))
        return std::nullopt;
    const bool automatic = infrast_plan_auto(entry);
    InfrastPlanTarget target;
    if (auto failure = resolve_params(params, resolver, automatic, target))
        return failure;
    if (automatic) {
        if (target.plans.empty() || target.plans.size() != target.plan_count)
            return InfrastParamFailure { "params.filename", "invalid_infrast_plan" };
        // 写入路径会把旧绝对路径规范化成逻辑 ID，运行中按同一身份复核。
        decision.locked["infrast"]["filename"] = target.id;
        pick_period(target, now_ms, decision);
    }
    return std::nullopt;
}

std::optional<InfrastParamFailure> expand_infrast_params(nlohmann::json& params,
    const InfrastPlanResolver& resolver)
{
    if (!is_custom_infrast(params)) {
        return std::nullopt;
    }
    InfrastPlanTarget target;
    if (auto failure = resolve_params(params, resolver, /*plan_auto=*/false, target))
        return failure;
    params["mode"] = kInfrastModeCustom;
    params["filename"] = std::move(target.path);
    return std::nullopt;
}

std::optional<InfrastQueueFailure> normalize_infrast_queue(nlohmann::json& queue,
    const InfrastPlanResolver& resolver)
{
    if (!queue.is_array()) {
        return std::nullopt;
    }
    for (std::size_t index = 0; index < queue.size(); ++index) {
        auto& entry = queue.at(index);
        if (!entry.is_object()) {
            continue;
        }
        const auto type = entry.find("type");
        if (type == entry.end() || !type->is_string()
            || type->get_ref<const std::string&>() != "Infrast") {
            continue;
        }
        const auto params = entry.find("params");
        if (params == entry.end()) {
            continue;
        }
        if (auto failure = normalize_infrast_params(*params, resolver, infrast_plan_auto(entry))) {
            return InfrastQueueFailure { index, std::move(*failure) };
        }
    }
    return std::nullopt;
}

} // namespace maaweb::webui::tasks
