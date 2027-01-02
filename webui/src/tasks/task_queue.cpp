#include "tasks/task_queue.h"
#include "tasks/fight.h"
#include "tasks/infrast.h"

#include <algorithm>
#include <span>
#include <string>
#include <utility>

namespace maaweb::webui::tasks {

namespace {

    // 对齐 WPF MallTask / AwardTask。兑换目标的偏好默认开启，商店默认关闭。
    using GuiSwitch = std::pair<const char*, bool>;
    constexpr GuiSwitch mall_defaults[] = {
        { "credit_fight_once_a_day", true },
        { "visit_friends_once_a_day", false },
    };
    constexpr GuiSwitch award_defaults[] = {
        { "green_ticket_store", false },
        { "green_ticket_floor1", true },
        { "green_ticket_floor2_headhunting_permit", true },
        { "green_ticket_floor2_recruitment_permit", true },
        { "yellow_ticket_store", false },
        { "yellow_ticket_headhunting_permit", true },
        { "yellow_ticket_module_data_block", true },
        { "red_ticket_store", false },
    };

    ParamFailure normalize_gui_switches(nlohmann::json& gui, const std::string& section,
        std::span<const GuiSwitch> defaults)
    {
        const auto prefs = gui.find(section);
        if (prefs == gui.end()) {
            return { };
        }
        if (!prefs->is_object()) {
            return { false, "gui." + section, "invalid_type" };
        }
        for (const auto& [key, _] : defaults) {
            if (const auto flag = prefs->find(key); flag != prefs->end() && !flag->is_boolean()) {
                return { false, "gui." + section + "." + key, "invalid_type" };
            }
        }
        if (prefs->empty()) {
            gui.erase(prefs);
        }
        return { };
    }

    nlohmann::json gui_switches(const nlohmann::json& entry, const char* section,
        std::span<const GuiSwitch> defaults)
    {
        const auto gui = entry.find("gui");
        const auto* prefs = gui != entry.end() && gui->contains(section) ? &gui->at(section) : nullptr;
        auto switches = nlohmann::json::object();
        for (const auto& [key, fallback] : defaults) {
            switches[key] = prefs ? prefs->value(key, fallback) : fallback;
        }
        return switches;
    }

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

    // gui 只记录关闭时的值。原始 JSON 或单项改参写入生效值时，清理过期缓存。
    ParamFailure normalize_recruit_gui(nlohmann::json& gui, const nlohmann::json& params)
    {
        auto it = gui.find("recruit");
        if (it == gui.end()) {
            return { };
        }
        if (!it->is_object()) {
            return { false, "gui.recruit", "invalid_type" };
        }
        auto& cache = *it;
        for (const std::string field : { "first_tags", "preserve_tags" }) {
            const auto key = "disabled_" + field;
            const auto tags = cache.find(key);
            if (tags == cache.end()) {
                continue;
            }
            if (!tags->is_array()
                || !std::all_of(tags->begin(), tags->end(), [](const auto& tag) { return tag.is_string(); })) {
                return { false, "gui.recruit." + key, "invalid_type" };
            }
            const auto active = params.find(field);
            const bool legacy_robot = field == "preserve_tags" && active == params.end()
                && params.value("skip_robot", false);
            if (legacy_robot || (active != params.end() && !active->empty())) {
                cache.erase(tags);
            }
        }
        const std::string key = "disabled_level3_recruitment_permit_reserve";
        if (const auto reserve = cache.find(key); reserve != cache.end()) {
            if (!reserve->is_number_integer()) {
                return { false, "gui.recruit." + key, "invalid_type" };
            }
            if (*reserve < 1 || *reserve > 999) {
                return { false, "gui.recruit." + key, "invalid_range" };
            }
            if (params.value("level3_recruitment_permit_reserve", 0) > 0) {
                cache.erase(reserve);
            }
        }
        if (cache.empty()) {
            gui.erase(it);
        }
        return { };
    }

    // StartUp 的账号切换开关只存于 gui.startup，不发送 core。
    // 旧配置缺失该键时按账号名非空迁移为开启（对齐 WPF StartUpTask.OnDeserialized）。
    ParamFailure normalize_startup_gui(nlohmann::json& gui, const nlohmann::json& params)
    {
        auto it = gui.find("startup");
        if (it == gui.end()) {
            const auto name = params.find("account_name");
            if (name == params.end() || !name->is_string()
                || name->get_ref<const std::string&>().empty()) {
                return { };
            }
            gui["startup"] = nlohmann::json { { "account_switch_enabled", true } };
            return { };
        }
        if (!it->is_object()) {
            return { false, "gui.startup", "invalid_type" };
        }
        if (const auto enabled = it->find("account_switch_enabled");
            enabled != it->end() && !enabled->is_boolean()) {
            return { false, "gui.startup.account_switch_enabled", "invalid_type" };
        }
        return { };
    }

} // namespace

nlohmann::json mall_gui_switches(const nlohmann::json& entry)
{
    return gui_switches(entry, "mall", mall_defaults);
}

nlohmann::json award_gui_switches(const nlohmann::json& entry)
{
    return gui_switches(entry, "award", award_defaults);
}

EntryValidation validate_task_entry(const nlohmann::json& entry, const TaskContext& context,
    UnknownTaskType unknown)
{
    if (!entry.is_object()) {
        return { false, "", "invalid_type", nlohmann::json() };
    }

    // 未知条目键拒绝；params / gui 内部未知键透传。
    for (const auto& [key, value] : entry.items()) {
        if (key != "type" && key != "enabled" && key != "params" && key != "name" && key != "gui") {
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
    if (spec == nullptr && unknown == UnknownTaskType::Reject) {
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

    const auto name_it = entry.find("name");
    if (name_it != entry.end() && !name_it->is_string()) {
        return { false, "name", "invalid_type", nlohmann::json() };
    }
    const auto gui_it = entry.find("gui");

    if (spec == nullptr) {
        // 未登记类型：只做结构校验，params / name / gui 原样保留。
        // 不做类型级规范化，也不补默认值——daemon 不知道这些字段的含义。
        nlohmann::json preserved {
            { "type", type },
            { "enabled", enabled },
            { "params", std::move(params) },
        };
        if (name_it != entry.end()) {
            preserved["name"] = *name_it;
        }
        if (gui_it != entry.end()) {
            if (!gui_it->is_object()) {
                return { false, "gui", "invalid_type", nlohmann::json() };
            }
            preserved["gui"] = *gui_it;
        }
        return { true, "", "", std::move(preserved), true };
    }

    const ParamFailure failure = normalize_task_params(*spec, params, context);
    if (!failure.ok) {
        return { false, failure.field, failure.reason, nlohmann::json() };
    }

    std::string name;
    if (name_it != entry.end()) {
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
    if (entry.contains("gui") || type == "Fight" || type == "StartUp") {
        auto gui = entry.value("gui", nlohmann::json::object());
        if (!gui.is_object()) {
            return { false, "gui", "invalid_type", nlohmann::json() };
        }
        auto& normalized_params = normalized.at("params");
        ParamFailure result;
        if (type == "Fight") {
            result = normalize_fight(normalized_params, gui);
        } else if (type == "Infrast") {
            result = normalize_infrast_gui(gui, normalized_params);
        } else if (type == "Mall") {
            result = normalize_gui_switches(gui, "mall", mall_defaults);
        } else if (type == "Award") {
            result = normalize_gui_switches(gui, "award", award_defaults);
        } else if (type == "Recruit") {
            result = normalize_recruit_gui(gui, normalized_params);
        } else if (type == "StartUp") {
            result = normalize_startup_gui(gui, normalized_params);
        }
        if (!result.ok) {
            return { false, result.field, result.reason, nlohmann::json() };
        }
        if (!gui.empty()) {
            normalized["gui"] = std::move(gui);
        }
    }
    return { true, "", "", std::move(normalized) };
}

QueueValidation validate_task_queue(const nlohmann::json& queue, const TaskContext& context,
    UnknownTaskType unknown)
{
    if (!queue.is_array()) {
        return { false, 0, "queue", "invalid_type", nlohmann::json::array() };
    }

    nlohmann::json normalized = nlohmann::json::array();
    std::vector<UnknownTaskEntry> unknown_entries;
    for (std::size_t index = 0; index < queue.size(); ++index) {
        EntryValidation entry = validate_task_entry(queue.at(index), context, unknown);
        if (!entry.ok) {
            return { false, index, std::move(entry.field), std::move(entry.reason),
                nlohmann::json::array() };
        }
        if (entry.unknown_type) {
            unknown_entries.push_back(
                { index, queue.at(index).at("type").get<std::string>() });
        }
        normalized.push_back(std::move(entry.normalized));
    }

    return { true, 0, "", "", std::move(normalized), std::move(unknown_entries) };
}

bool same_queue_structure(const nlohmann::json& lhs, const nlohmann::json& rhs)
{
    if (!lhs.is_array() || !rhs.is_array() || lhs.size() != rhs.size()) {
        return false;
    }
    for (std::size_t index = 0; index < lhs.size(); ++index) {
        const nlohmann::json& a = lhs.at(index);
        const nlohmann::json& b = rhs.at(index);
        if (a.at("type") != b.at("type")
            || a.at("enabled").get<bool>() != b.at("enabled").get<bool>()
            || a.value("name", std::string { }) != b.value("name", std::string { })) {
            return false;
        }
    }
    return true;
}

} // namespace maaweb::webui::tasks
