#include "tasks/infrast.h"

#include <nlohmann/json.hpp>

#include <utility>

namespace maaweb::webui::tasks {

namespace {

    using Json = nlohmann::json;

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
