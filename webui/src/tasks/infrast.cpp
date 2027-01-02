#include "tasks/infrast.h"

#include "schedule/rule.h"

#include <algorithm>
#include <set>
#include <utility>

namespace maaweb::webui::tasks {

namespace {

    using Json = nlohmann::json;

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

    bool custom_mode(const Json& params)
    {
        const auto mode = params.find("mode");
        return mode != params.end() && mode->is_number_integer()
            && mode->get<long long>() == kInfrastModeCustom;
    }

    std::optional<InfrastParamFailure> resolve_params(Json& params,
        const InfrastPlanResolver& resolver, bool expand)
    {
        const auto filename = params.find("filename");
        if (filename == params.end() || !filename->is_string()
            || filename->get_ref<const std::string&>().empty()) {
            return InfrastParamFailure { "params.filename", "missing_field" };
        }
        std::string code;
        const auto target = resolver ? resolver(filename->get_ref<const std::string&>(), code)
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
        if (plan_index < 0 || static_cast<std::size_t>(plan_index) >= target->plan_count) {
            return InfrastParamFailure { "params.plan_index", "infrast_plan_index_out_of_range" };
        }
        params["filename"] = expand ? Json(target->path) : Json(target->id);
        return std::nullopt;
    }

} // namespace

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

std::optional<InfrastParamFailure> normalize_infrast_params(nlohmann::json& params,
    const InfrastPlanResolver& resolver)
{
    if (!params.is_object() || !custom_mode(params)) {
        return std::nullopt;
    }
    return resolve_params(params, resolver, /*expand=*/false);
}

std::optional<InfrastParamFailure> expand_infrast_params(nlohmann::json& params,
    const InfrastPlanResolver& resolver)
{
    if (!params.is_object() || !custom_mode(params)) {
        return std::nullopt;
    }
    return resolve_params(params, resolver, /*expand=*/true);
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
        if (auto failure = normalize_infrast_params(*params, resolver)) {
            return InfrastQueueFailure { index, std::move(*failure) };
        }
    }
    return std::nullopt;
}

} // namespace maaweb::webui::tasks
