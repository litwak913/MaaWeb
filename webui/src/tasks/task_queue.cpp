#include "tasks/task_queue.h"

#include <string>
#include <utility>

namespace maaweb::webui::tasks {

namespace {

    // 去 CR/LF 并 trim；空结果表示未设置自定义名称（对齐 WPF RenameTask 处理）。
    std::string normalize_task_name(const std::string& raw)
    {
        std::string cleaned;
        cleaned.reserve(raw.size());
        for (const char ch : raw) {
            if (ch != '\r' && ch != '\n') {
                cleaned.push_back(ch);
            }
        }
        constexpr const char* spaces = " \t\f\v";
        const auto first = cleaned.find_first_not_of(spaces);
        if (first == std::string::npos) {
            return { };
        }
        const auto last = cleaned.find_last_not_of(spaces);
        return cleaned.substr(first, last - first + 1);
    }

    std::string entry_name(const nlohmann::json& entry)
    {
        const auto it = entry.find("name");
        if (it == entry.end() || !it->is_string()) {
            return { };
        }
        return it->get_ref<const std::string&>();
    }

} // namespace

EntryValidation validate_task_entry(const nlohmann::json& entry)
{
    if (!entry.is_object()) {
        return { false, "", "invalid_type", nlohmann::json() };
    }

    // 条目仅允许 type / enabled / params / name：未知键拒绝（M3 Q4，P1.1 增 name）
    for (const auto& [key, value] : entry.items()) {
        if (key != "type" && key != "enabled" && key != "params" && key != "name") {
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
    // 全局派生字段不作为任务配置保存（旧配置/原始 JSON 残留忽略并下次保存清理）
    strip_derived_task_params(type, params);
    // core SwitchThemeTask::set_params 强制要求 themes 键存在；空数组合法（core 跳过任务）
    if (type == "SwitchTheme" && !params.contains("themes")) {
        params["themes"] = nlohmann::json::array();
    }

    std::string name;
    if (const auto name_it = entry.find("name"); name_it != entry.end()) {
        if (!name_it->is_string()) {
            return { false, "name", "invalid_type", nlohmann::json() };
        }
        name = normalize_task_name(name_it->get_ref<const std::string&>());
    }

    nlohmann::json normalized {
        { "type", type },
        { "enabled", enabled },
        { "params", std::move(params) },
    };
    if (!name.empty()) {
        normalized["name"] = std::move(name);
    }
    return { true, "", "", std::move(normalized) };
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

bool same_queue_structure(const nlohmann::json& lhs, const nlohmann::json& rhs)
{
    if (!lhs.is_array() || !rhs.is_array() || lhs.size() != rhs.size()) {
        return false;
    }
    for (std::size_t index = 0; index < lhs.size(); ++index) {
        const nlohmann::json& a = lhs.at(index);
        const nlohmann::json& b = rhs.at(index);
        if (!a.is_object() || !b.is_object()) {
            return false;
        }
        const auto type_a = a.find("type");
        const auto type_b = b.find("type");
        if (type_a == a.end() || type_b == b.end() || *type_a != *type_b) {
            return false;
        }
        const auto enabled_a = a.find("enabled");
        const auto enabled_b = b.find("enabled");
        const bool enabled_va = enabled_a == a.end() || !enabled_a->is_boolean() || enabled_a->get<bool>();
        const bool enabled_vb = enabled_b == b.end() || !enabled_b->is_boolean() || enabled_b->get<bool>();
        if (enabled_va != enabled_vb) {
            return false;
        }
        if (entry_name(a) != entry_name(b)) {
            return false;
        }
    }
    return true;
}

} // namespace maaweb::webui::tasks
