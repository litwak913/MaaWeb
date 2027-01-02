#include "tasks/task_registry.h"

#include "core/task_contract.h"
#include "schedule/game_calendar.h"

#include <spdlog/spdlog.h>

#include <algorithm>
#include <iterator>
#include <optional>
#include <string>
#include <utility>

namespace maaweb::webui::tasks {

namespace {

    FieldSpec f_str(std::string_view name, std::string_view def = "", bool required = false,
        bool runtime = false)
    {
        return FieldSpec { name, FieldKind::String, required, std::string(def), { }, std::nullopt,
            std::nullopt, runtime };
    }

    FieldSpec f_int(std::string_view name, long long def, std::optional<long long> min = std::nullopt,
        std::optional<long long> max = std::nullopt, bool required = false, bool runtime = false)
    {
        FieldSpec spec { name, FieldKind::Int, required, def, { }, std::nullopt, std::nullopt,
            runtime };
        if (min) {
            spec.min_value = static_cast<double>(*min);
        }
        if (max) {
            spec.max_value = static_cast<double>(*max);
        }
        return spec;
    }

    FieldSpec f_number(std::string_view name, double def, bool required = false, bool runtime = false)
    {
        return FieldSpec { name, FieldKind::Number, required, def, { }, std::nullopt, std::nullopt,
            runtime };
    }

    FieldSpec f_bool(std::string_view name, bool def, bool required = false, bool runtime = false)
    {
        return FieldSpec { name, FieldKind::Bool, required, def, { }, std::nullopt, std::nullopt,
            runtime };
    }

    FieldSpec f_enum(std::string_view name, std::vector<nlohmann::json> values,
        nlohmann::json def, bool required = false, bool runtime = false)
    {
        return FieldSpec { name, FieldKind::Enum, required, std::move(def), std::move(values),
            std::nullopt, std::nullopt, runtime };
    }

    FieldSpec f_str_array(std::string_view name, bool required = false, bool runtime = false,
        nlohmann::json def = nlohmann::json::array())
    {
        return FieldSpec { name, FieldKind::StringArray, required, std::move(def), { },
            std::nullopt, std::nullopt, runtime };
    }

    FieldSpec f_json(std::string_view name, nlohmann::json def = nlohmann::json::object(),
        bool required = false, bool runtime = false)
    {
        return FieldSpec { name, FieldKind::Json, required, std::move(def), { }, std::nullopt,
            std::nullopt, runtime };
    }

    std::vector<TaskTypeSpec> build_task_types()
    {
        // 字段与运行中可编辑性对齐各任务的 set_params。未列出的字段透传，
        // 无字段表的类型使用原始 JSON 编辑器；client_type/server 在派发前注入。
        std::vector<TaskTypeSpec> types;
        types.reserve(std::size(core::kTaskTypes));
        for (const auto type : core::kTaskTypes) {
            TaskTypeSpec spec { type, "TaskQueue.Task." + std::string(type), { } };
            if (type == "StartUp") {
                spec.runtime_params_supported = true;
                spec.fields = {
                    f_str("account_name", "", false, true),
                    f_bool("start_game_enabled", false, false, true),
                };
            } else if (type == "CloseDown") {
                spec.label_key = "TaskQueue.PostAction.ExitArknights";
                spec.runtime_params_supported = true;
            } else if (type == "Fight") {
                spec.runtime_params_supported = true;
                spec.fields = {
                    f_str("stage"),
                    f_int("medicine", 0, 0, 2147483647LL, false, true),
                    f_int("medicine_expire_days", 0, 0, 2147483647LL, false, true),
                    f_int("stone", 0, 0, 2147483647LL, false, true),
                    f_int("times", 2147483647LL, 0, 2147483647LL, false, true),
                    f_int("series", 1, -1, 10, false, true),
                    f_bool("report_to_penguin", false, false, true),
                    f_str("penguin_id", "", false, true),
                    f_bool("report_to_yituliu", false, false, true),
                    f_str("yituliu_id", "", false, true),
                    f_bool("DrGrandet", false, false, true),
                    f_json("drops", nlohmann::json::object(), false, true),
                };
            } else if (type == "Award") {
                spec.runtime_params_supported = true;
                spec.fields = {
                    f_bool("award", true, false, true),
                    f_bool("mail", false, false, true),
                    f_bool("recruit", false, false, true),
                    f_bool("orundum", false, false, true),
                    f_bool("mining", false, false, true),
                    f_bool("specialaccess", false, false, true),
                    f_bool("signinevent", false, false, true),
                    // AwardTask::set_params 在运行中只更新上面的基础任务。
                    f_bool("green_ticket_floor1", false),
                    f_bool("green_ticket_floor2_headhunting_permit", false),
                    f_bool("green_ticket_floor2_recruitment_permit", false),
                    f_bool("yellow_ticket_headhunting_permit", false),
                    f_bool("yellow_ticket_module_data_block", false),
                    f_bool("red_ticket_module_data_block", false),
                };
            } else if (type == "Mall") {
                spec.runtime_params_supported = true;
                spec.fields = {
                    f_bool("shopping", true, false, true),
                    f_bool("visit_friends", true, false, true),
                    f_str_array("buy_first", false, true),
                    f_str_array("blacklist", false, true),
                    f_bool("only_buy_discount", false, false, true),
                    f_bool("reserve_max_credit", false, false, true),
                    f_bool("force_shopping_if_credit_full", false, false, true),
                    f_bool("credit_fight", false, false, true),
                    f_int("formation_index", 0, std::nullopt, std::nullopt, false, true),
                };
            } else if (type == "Infrast") {
                spec.runtime_params_supported = true;
                spec.fields = {
                    f_enum("mode", { 0, 10000, 20000 }, 0),
                    f_str_array("facility", /*required=*/true),
                    f_enum("drones",
                        { "_NotUse", "Money", "SyntheticJade", "CombatRecord", "PureGold", "OriginStone",
                            "Chip" },
                        "Money", false, true),
                    f_number("threshold", 0.3, false, true),
                    f_bool("continue_training", false, false, true),
                    f_bool("dorm_notstationed_enabled", true, false, true),
                    f_bool("dorm_trust_enabled", true, false, true),
                    f_bool("reception_message_board", true, false, true),
                    f_bool("reception_clue_exchange", true, false, true),
                    f_bool("reception_send_clue", true, false, true),
                    f_bool("replenish", true, false, true),
                    f_str("filename"),
                    f_int("plan_index", 0),
                    f_bool("fiammetta_recovery_enabled", false, false, true),
                    f_str_array("fiammetta_targets", false, true,
                        nlohmann::json::array({ "清流", "可露希尔", "但书" })),
                    f_bool("use_pinus_sylvestris", false, false, true),
                    f_bool("use_perception_information", false, false, true),
                    f_bool("use_worldly_plight", false, false, true),
                    f_bool("use_abyssal_hunter", false, false, true),
                };
            } else if (type == "Recruit") {
                spec.runtime_params_supported = true;
                spec.fields = {
                    f_json("select", nlohmann::json::array(), /*required=*/true, true),
                    f_json("confirm", nlohmann::json::array(), /*required=*/true, true),
                    f_int("times", 0, 0, std::nullopt, false, true),
                    f_json("recruitment_time", nlohmann::json::object(), false, true),
                    f_enum("extra_tags_mode", { 0, 1, 2 }, 0, false, true),
                    f_str_array("first_tags", false, true),
                    f_bool("refresh", false, false, true),
                    f_bool("force_refresh", true, false, true),
                    f_int("level3_recruitment_permit_reserve", 0, std::nullopt, std::nullopt, false, true),
                    f_str_array("preserve_tags", false, true),
                    f_bool("skip_robot", false, false, true),
                    f_bool("set_time", true, false, true),
                    f_int("expedite_times", 0, std::nullopt, std::nullopt, false, true),
                    f_bool("report_to_penguin", false, false, true),
                    f_str("penguin_id", "", false, true),
                    f_bool("report_to_yituliu", false, false, true),
                    f_str("yituliu_id", "", false, true),
                };
            } else if (type == "Roguelike") {
                spec.fields = {
                    f_enum("theme",
                        { "Phantom", "Mizuki", "Sami", "Sarkaz", "JieGarden", "BlackFlow" },
                        "Phantom"),
                    f_enum("mode", { 0, 1, 4, 5, 6, 7, 10001, 20001, 30001, 30003 }, 0),
                    f_int("difficulty", -1),
                    f_str("squad"),
                    f_str("roles"),
                    f_str("core_char"),
                    f_bool("use_support", false),
                    f_json("core_char_list", nlohmann::json::array()),
                    f_int("starts_count", 2147483647LL),
                    f_bool("stop_at_final_boss", false),
                    f_bool("stop_at_max_level", false),
                    f_bool("investment_enabled", true),
                    f_bool("investment_with_more_score", false),
                    f_int("investments_count", 2147483647LL),
                    f_bool("stop_when_investment_full", false),
                    f_bool("refresh_trader_with_dice", false),
                    f_str_array("start_foldartal_list"),
                    f_bool("collectible_mode_shopping", false),
                    f_json("collectible_mode_start_list", nlohmann::json::object()),
                    f_str("first_floor_foldartal"),
                    f_bool("start_with_elite_two", false),
                    f_bool("only_start_with_elite_two", false),
                    f_str("collectible_mode_squad"),
                    f_str("collectible_mode_roles"),
                    f_json("collectible_mode_core_char_list", nlohmann::json::array()),
                    f_bool("monthly_squad_auto_iterate", false),
                    f_bool("monthly_squad_check_comms", false),
                    f_bool("deep_exploration_auto_iterate", false),
                    f_int("find_playTime_target", 0, 1, 3),
                    f_str_array("expected_collapsal_paradigms"),
                    f_bool("use_nonfriend_support", false),
                    f_str("start_with_seed"),
                    f_str("blackflow_strategy"),
                    f_str_array("blackflow_start_animals"),
                    f_int("blackflow_start_rewards", 0, 0, 4095),
                    f_bool("blackflow_start_utopia", false),
                    f_str_array("blackflow_start_reward_priority"),
                };
            } else if (type == "SwitchTheme") {
                auto themes = f_str_array("themes");
                themes.fill_default = true;
                spec.fields = { themes };
            }
            types.push_back(std::move(spec));
        }
        return types;
    }

    ParamFailure fail(std::string field, std::string reason)
    {
        return ParamFailure { false, std::move(field), std::move(reason) };
    }

    bool has_derived_client_type(std::string_view type)
    {
        return type == "StartUp" || type == "CloseDown" || type == "Fight";
    }

    bool has_derived_server(std::string_view type)
    {
        return type == "Fight" || type == "Recruit";
    }

    std::string trim_copy(std::string_view input)
    {
        constexpr std::string_view spaces = " \t\r\n\f\v";
        const auto first = input.find_first_not_of(spaces);
        if (first == std::string_view::npos) {
            return { };
        }
        const auto last = input.find_last_not_of(spaces);
        return std::string(input.substr(first, last - first + 1));
    }

    bool supports_account_switch(std::string_view client_type)
    {
        return client_type == "Official" || client_type == "Bilibili" || client_type == "txwy"
            || client_type == "YoStarKR";
    }

    bool startup_account_switch_enabled(const nlohmann::json& params, const nlohmann::json* gui)
    {
        if (gui != nullptr && gui->is_object()) {
            if (const auto startup = gui->find("startup");
                startup != gui->end() && startup->is_object()) {
                if (const auto enabled = startup->find("account_switch_enabled");
                    enabled != startup->end() && enabled->is_boolean()) {
                    return enabled->get<bool>();
                }
            }
        }
        if (const auto name = params.find("account_name");
            name != params.end() && name->is_string()) {
            return !trim_copy(name->get_ref<const std::string&>()).empty();
        }
        return false;
    }

    const char* field_kind_name(FieldKind kind)
    {
        switch (kind) {
        case FieldKind::String:
            return "string";
        case FieldKind::Int:
            return "int";
        case FieldKind::Number:
            return "number";
        case FieldKind::Bool:
            return "bool";
        case FieldKind::Enum:
            return "enum";
        case FieldKind::StringArray:
            return "string_array";
        case FieldKind::Json:
            return "json";
        }
        return "json";
    }

} // namespace

const std::vector<TaskTypeSpec>& task_types()
{
    static const std::vector<TaskTypeSpec> types = build_task_types();
    return types;
}

const TaskTypeSpec* find_task_type(std::string_view type)
{
    for (const TaskTypeSpec& spec : task_types()) {
        if (spec.type == type) {
            return &spec;
        }
    }
    return nullptr;
}

ParamFailure normalize_task_params(
    const TaskTypeSpec& spec, nlohmann::json& params, const TaskContext& context)
{
    if (!params.is_object()) {
        return fail("params", "invalid_params_type");
    }

    for (const FieldSpec& field : spec.fields) {
        const std::string name { field.name };
        auto it = params.find(name);
        if (it == params.end() && field.fill_default) {
            it = params.emplace(name, field.default_value).first;
        }
        if (it == params.end()) {
            if (field.required) {
                return fail("params." + name, "missing_field");
            }
            continue;
        }

        const nlohmann::json& value = *it;
        const std::string path = "params." + name;

        bool type_ok;
        switch (field.kind) {
        case FieldKind::String:
            type_ok = value.is_string();
            break;
        case FieldKind::Int:
            type_ok = value.is_number_integer();
            break;
        case FieldKind::Number:
            type_ok = value.is_number();
            break;
        case FieldKind::Bool:
            type_ok = value.is_boolean();
            break;
        case FieldKind::Enum:
            if (std::find(field.enum_values.begin(), field.enum_values.end(), value)
                == field.enum_values.end()) {
                return fail(path, "invalid_field");
            }
            continue;
        case FieldKind::StringArray:
            type_ok = value.is_array()
                && std::all_of(value.begin(), value.end(),
                    [](const nlohmann::json& item) { return item.is_string(); });
            break;
        case FieldKind::Json:
            type_ok = value.is_structured() && value.type() == field.default_value.type();
            break;
        }
        if (!type_ok) {
            return fail(path, "invalid_type");
        }

        if (field.kind == FieldKind::Int || field.kind == FieldKind::Number) {
            const double numeric = value.get<double>();
            if ((field.min_value && numeric < *field.min_value)
                || (field.max_value && numeric > *field.max_value)) {
                return fail(path, "invalid_range");
            }
        }
    }

    if (spec.type == "Recruit") {
        for (const auto* field : { "select", "confirm" }) {
            const auto& levels = params.at(field);
            if (!std::all_of(levels.begin(), levels.end(), [](const auto& level) { return level.is_number(); })) {
                return fail(std::string("params.") + field, "invalid_type");
            }
        }
        if (const auto times = params.find("recruitment_time"); times != params.end()) {
            for (const auto* level : { "3", "4", "5", "6" }) {
                if (times->contains(level) && !times->at(level).is_number_integer()) {
                    return fail("params.recruitment_time", "invalid_type");
                }
            }
        }
        // 即使通过原始 JSON 粘贴了 WPF 的 GUI 开关也不发给 core。
        for (const auto* key : { "gui", "PreferTagEnabled", "PreserveTagEnabled",
                 "Level3RecruitmentPermitReserveEnabled" }) {
            params.erase(key);
        }
        // 加急许可仅本轮有效（对齐上游 UseExpedited 的 [JsonIgnore]）：任何来源的持久化值
        // 都不落盘，只有 POST /api/start 的 recruit_expedite_once 会在追加与热更新前注入。
        if (const auto expedite = params.find("expedite"); expedite != params.end()) {
            if (expedite->is_boolean() && expedite->get<bool>()) {
                spdlog::debug("丢弃持久化的 Recruit expedite：加急许可仅本轮有效");
            }
            params.erase(expedite);
        }
    }
    // 原始 JSON 也可能混入任务偏好或 WPF 执行时间。仅保留 core 参数和未知扩展。
    if (spec.type == "Mall") {
        for (const auto* key : { "gui", "records", "credit_fight_once_a_day", "visit_friends_once_a_day",
                 "CreditFightOnceADay", "VisitFriendsOnceADay", "CreditFightLastTime", "VisitFriendsLastTime" }) {
            params.erase(key);
        }
    }
    if (spec.type == "Award") {
        for (const auto* key : { "gui", "records", "green_ticket_store", "yellow_ticket_store", "red_ticket_store",
                 "GreenTicketStore", "YellowTicketStore", "RedTicketStore", "GreenTicketStoreLastDate",
                 "YellowTicketStoreLastDate", "RedTicketStoreLastDate" }) {
            params.erase(key);
        }
    }
    if (spec.type == "StartUp") {
        // 账号切换开关只属于任务 GUI 状态；旧 WPF 字段即使粘进 params 也不下发 core。
        for (const auto* key : { "gui", "AccountSwitchEnabled", "account_switch_enabled" }) {
            params.erase(key);
        }
        if (const auto name = params.find("account_name"); name != params.end()) {
            if (name->is_string()) {
                const std::string trimmed
                    = trim_copy(name->get_ref<const std::string&>());
                if (trimmed.empty()) {
                    params.erase(name);
                } else {
                    *name = trimmed;
                }
            }
        }
        const bool can_switch = !context.pc_connection
            && supports_account_switch(context.client_type);
        if (!can_switch) {
            params.erase("account_name");
        }
        if (context.pc_connection) {
            // 对齐 WPF GameSettings.StartGame 的 PC 连接 getter：强制不启动客户端。
            params["start_game_enabled"] = false;
        }
    }
    if (has_derived_client_type(spec.type)) {
        params.erase("client_type");
    }
    if (has_derived_server(spec.type)) {
        params.erase("server");
    }
    return { };
}

void apply_derived_task_params(std::string_view type, nlohmann::json& params,
    const TaskContext& context, const nlohmann::json* gui)
{
    if (has_derived_client_type(type)) {
        params["client_type"] = context.client_type;
    }
    if (has_derived_server(type)) {
        params["server"] = schedule::server_for_client_type(context.client_type);
    }
    if (type == "StartUp") {
        const bool can_switch = !context.pc_connection
            && supports_account_switch(context.client_type);
        const bool switch_enabled = startup_account_switch_enabled(params, gui);
        std::string account;
        if (can_switch && switch_enabled) {
            if (const auto name = params.find("account_name");
                name != params.end() && name->is_string()) {
                account = trim_copy(name->get_ref<const std::string&>());
            }
        }
        if (account.empty()) {
            params.erase("account_name");
        } else {
            params["account_name"] = account;
        }
        if (context.pc_connection) {
            params["start_game_enabled"] = false;
        }
    }
}

void apply_derived_task_params(std::string_view type, nlohmann::json& params,
    std::string_view client_type)
{
    apply_derived_task_params(
        type, params, TaskContext { std::string(client_type), false }, nullptr);
}

nlohmann::json describe_task_types()
{
    nlohmann::json types = nlohmann::json::array();
    for (const TaskTypeSpec& spec : task_types()) {
        nlohmann::json fields = nlohmann::json::array();
        for (const FieldSpec& field : spec.fields) {
            nlohmann::json item = {
                { "name", field.name },
                { "kind", field_kind_name(field.kind) },
                { "default", field.default_value },
            };
            if (field.required) {
                item["required"] = true;
            }
            if (!field.enum_values.empty()) {
                item["values"] = field.enum_values;
            }
            if (field.min_value) {
                item["min"] = *field.min_value;
            }
            if (field.max_value) {
                item["max"] = *field.max_value;
            }
            item["runtime_editable"] = field.runtime_editable;
            fields.push_back(std::move(item));
        }
        types.push_back({
            { "type", spec.type },
            { "label_key", spec.label_key },
            { "runtime_params_supported", spec.runtime_params_supported },
            { "fields", std::move(fields) },
        });
    }
    return nlohmann::json { { "types", std::move(types) } };
}

} // namespace maaweb::webui::tasks
