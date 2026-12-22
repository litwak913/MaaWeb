#include "tasks/task_queue.h"

#include <string>
#include <utility>

namespace maaweb::webui::tasks {

EntryValidation validate_task_entry(const nlohmann::json& entry)
{
    if (!entry.is_object()) {
        return { false, "", "invalid_type", nlohmann::json() };
    }

    // 条目仅允许 type / enabled / params：未知键拒绝（M3 Q4）
    for (const auto& [key, value] : entry.items()) {
        if (key != "type" && key != "enabled" && key != "params") {
            return { false, key, "invalid_field", nlohmann::json() };
        }
    }

    const auto type_it = entry.find("type");
    if (type_it == entry.end()) {
        return { false, "type", "missing_field", nlohmann::json() };
    }
    if (!type_it->is_string() || type_it->get_ref<const std::string&>().empty()) {
        return { false, "type", "invalid_type", nlohmann::json() };
    }
    const std::string& type = type_it->get_ref<const std::string&>();
    const TaskTypeSpec* spec = find_task_type(type);
    if (spec == nullptr) {
        return { false, "type", "unknown_type", nlohmann::json() };
    }

    bool enabled = true;
    if (const auto enabled_it = entry.find("enabled"); enabled_it != entry.end()) {
        if (!enabled_it->is_boolean()) {
            return { false, "enabled", "invalid_enabled", nlohmann::json() };
        }
        enabled = enabled_it->get<bool>();
    }

    nlohmann::json params = nlohmann::json::object();
    if (const auto params_it = entry.find("params"); params_it != entry.end()) {
        if (!params_it->is_object()) {
            return { false, "params", "invalid_params_type", nlohmann::json() };
        }
        params = *params_it;
    }

    const ParamFailure failure = validate_task_params(*spec, params);
    if (!failure.ok) {
        return { false, failure.field, failure.reason, nlohmann::json() };
    }

    return { true, "", "",
        nlohmann::json {
            { "type", type },
            { "enabled", enabled },
            { "params", std::move(params) },
        } };
}

QueueValidation validate_task_queue(const nlohmann::json& queue)
{
    if (!queue.is_array()) {
        return { false, 0, "queue", "invalid_type", nlohmann::json::array() };
    }

    nlohmann::json normalized = nlohmann::json::array();
    for (std::size_t index = 0; index < queue.size(); ++index) {
        EntryValidation entry = validate_task_entry(queue.at(index));
        if (!entry.ok) {
            return { false, index, std::move(entry.field), std::move(entry.reason),
                nlohmann::json::array() };
        }
        normalized.push_back(std::move(entry.normalized));
    }

    return { true, 0, "", "", std::move(normalized) };
}

} // namespace maaweb::webui::tasks
