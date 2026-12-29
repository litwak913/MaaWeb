#include "tasks/task_registry.h"

#include <algorithm>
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

    FieldSpec f_str_array(std::string_view name, bool required = false, bool runtime = false)
    {
        return FieldSpec { name, FieldKind::StringArray, required, nlohmann::json::array(), { },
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
        // 事实来源：MaaAssistantArknights/src/MaaCore/Assistant.cpp:append_task 的
        // 发布分支白名单（20 型；DebugTask 仅 ASST_DEBUG 构建可见，不登记）。
        // 字段对齐各 Task/Interface/*Task.cpp 的 set_params（M3 Q1/Q7 + 011 P3.4：8 型
        // 提供结构化字段表，CloseDown 与其余 11 型 fields 为空 = 原始 JSON 对象编辑器；
        // 未列出的字段由注册表透传，不做字段级校验）。全局派生字段（client_type/server）
        // 不进入 descriptor，由 daemon 派发前注入（013 S1）。
        return {
            // 运行中能力元数据（Fight/Infrast 等）对齐 core InterfaceTask::set_params：
            // 运行中会被忽略/仅排队期生效的字段保守标 false，由前端据此锁定控件；
            // 后端仍透传 set_task_params，最终受理与否以 core 返回值为准。
            TaskTypeSpec { "StartUp", "TaskQueue.Task.StartUp",
                {
                    f_str("account_name", "", false, true),
                    f_bool("start_game_enabled", false, false, true),
                },
                true },
            TaskTypeSpec { "CloseDown", "TaskQueue.PostAction.ExitArknights", { }, true },
            TaskTypeSpec { "Fight", "TaskQueue.Task.Fight",
                {
                    f_str("stage"),
                    f_int("medicine", 0, std::nullopt, std::nullopt, false, true),
                    f_int("medicine_expire_days", 0, 0, std::nullopt, false, true),
                    f_int("stone", 0, std::nullopt, std::nullopt, false, true),
                    f_int("times", 2147483647LL, std::nullopt, std::nullopt, false, true),
                    f_int("series", 1, -1, 10, false, true),
                    f_bool("report_to_penguin", false, false, true),
                    f_str("penguin_id", "", false, true),
                    f_bool("report_to_yituliu", false, false, true),
                    f_str("yituliu_id", "", false, true),
                    f_bool("DrGrandet", false, false, true),
                    f_json("drops", nlohmann::json::object(), false, true),
                },
                true },
            TaskTypeSpec { "Award", "TaskQueue.Task.Award",
                {
                    f_bool("award", true, false, true),
                    f_bool("mail", false, false, true),
                    f_bool("recruit", false, false, true),
                    f_bool("orundum", false, false, true),
                    f_bool("mining", false, false, true),
                    f_bool("specialaccess", false, false, true),
                    f_bool("signinevent", false, false, true),
                },
                true },
            TaskTypeSpec { "Mall", "TaskQueue.Task.Mall",
                {
                    f_bool("shopping", true, false, true),
                    f_bool("visit_friends", true, false, true),
                    f_str_array("buy_first", false, true),
                    f_str_array("blacklist", false, true),
                    f_bool("only_buy_discount", false, false, true),
                    f_bool("reserve_max_credit", false, false, true),
                    f_bool("force_shopping_if_credit_full", false, false, true),
                    f_bool("credit_fight", false, false, true),
                    f_int("formation_index", 0, std::nullopt, std::nullopt, false, true),
                },
                true },
            TaskTypeSpec { "Infrast", "TaskQueue.Task.Infrast",
                {
                    f_enum("mode", { 0, 10000, 20000 }, 0),
                    f_str_array("facility", /*required=*/true),
                    f_enum("drones",
                        { "_NotUse", "Money", "SyntheticJade", "CombatRecord", "PureGold", "OriginStone",
                            "Chip" },
                        "_NotUse", false, true),
                    f_number("threshold", 0.3, false, true),
                    f_bool("continue_training", false, false, true),
                    f_bool("dorm_notstationed_enabled", false, false, true),
                    f_bool("dorm_trust_enabled", false, false, true),
                    f_bool("reception_message_board", true, false, true),
                    f_bool("reception_clue_exchange", true, false, true),
                    f_bool("reception_send_clue", true, false, true),
                    f_bool("replenish", false, false, true),
                    f_str("filename"),
                    f_int("plan_index", 0),
                    f_bool("fiammetta_recovery_enabled", false, false, true),
                    f_str_array("fiammetta_targets", false, true),
                    f_bool("use_pinus_sylvestris", false, false, true),
                    f_bool("use_perception_information", false, false, true),
                    f_bool("use_worldly_plight", false, false, true),
                    f_bool("use_abyssal_hunter", false, false, true),
                },
                true },
            TaskTypeSpec { "Recruit", "TaskQueue.Task.Recruit",
                {
                    f_json("select", nlohmann::json::array(), /*required=*/true, true),
                    f_json("confirm", nlohmann::json::array(), /*required=*/true, true),
                    f_int("times", 0, std::nullopt, std::nullopt, false, true),
                    f_bool("expedite", false, false, true),
                    f_int("expedite_times", 0, std::nullopt, std::nullopt, false, true),
                    f_enum("extra_tags_mode", { 0, 1, 2 }, 0, false, true),
                    f_bool("refresh", false, false, true),
                    f_bool("set_time", true, false, true),
                    f_bool("force_refresh", true, false, true),
                    f_bool("skip_robot", false, false, true),
                    f_str_array("first_tags", false, true),
                    f_str_array("preserve_tags", false, true),
                    f_int("level3_recruitment_permit_reserve", 0, std::nullopt, std::nullopt, false, true),
                    f_json("recruitment_time", nlohmann::json::object(), false, true),
                    f_bool("report_to_penguin", false, false, true),
                    f_str("penguin_id", "", false, true),
                    f_bool("report_to_yituliu", false, false, true),
                    f_str("yituliu_id", "", false, true),
                },
                true },
            TaskTypeSpec { "Roguelike", "TaskQueue.Task.Roguelike",
                {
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
                } },
            TaskTypeSpec { "Copilot", "TaskQueue.Task.Copilot", { } },
            TaskTypeSpec { "SSSCopilot", "TaskQueue.Task.SSSCopilot", { } },
            TaskTypeSpec { "ParadoxCopilot", "TaskQueue.Task.ParadoxCopilot", { } },
            TaskTypeSpec { "SingleStep", "TaskQueue.Task.SingleStep", { } },
            TaskTypeSpec { "VideoRecognition", "TaskQueue.Task.VideoRecognition", { } },
            TaskTypeSpec { "Depot", "TaskQueue.Task.Depot", { } },
            TaskTypeSpec { "OperBox", "TaskQueue.Task.OperBox", { } },
            TaskTypeSpec { "Reclamation", "TaskQueue.Task.Reclamation", { } },
            TaskTypeSpec { "StrongholdProtocol", "TaskQueue.Task.StrongholdProtocol", { } },
            TaskTypeSpec { "SwitchTheme", "TaskQueue.Task.SwitchTheme",
                { f_str_array("themes") } },
            TaskTypeSpec { "Custom", "TaskQueue.Task.Custom", { } },
            TaskTypeSpec { "OperProgress", "TaskQueue.Task.OperProgress", { } },
        };
    }

    ParamFailure fail(std::string field, std::string reason)
    {
        return ParamFailure { false, std::move(field), std::move(reason) };
    }

} // namespace

const std::vector<TaskTypeSpec>& task_types()
{
    static const std::vector<TaskTypeSpec> types = build_task_types();
    return types;
}

const TaskTypeSpec* find_task_type(std::string_view type)
{
    if (type.empty()) {
        return nullptr;
    }
    for (const TaskTypeSpec& spec : task_types()) {
        if (spec.type == type) {
            return &spec;
        }
    }
    return nullptr;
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

ParamFailure validate_task_params(const TaskTypeSpec& spec, const nlohmann::json& params)
{
    if (!params.is_object()) {
        return fail("params", "invalid_params_type");
    }

    for (const FieldSpec& field : spec.fields) {
        const std::string name { field.name };
        const auto it = params.find(name);
        if (it == params.end()) {
            if (field.required) {
                return fail("params." + name, "missing_field");
            }
            continue;
        }

        const nlohmann::json& value = *it;
        const std::string path = "params." + name;

        if (field.kind == FieldKind::Enum) {
            const bool matched = std::any_of(field.enum_values.begin(), field.enum_values.end(),
                [&](const nlohmann::json& candidate) { return candidate == value; });
            if (!matched) {
                return fail(path, "invalid_field");
            }
            continue;
        }

        bool type_ok = true;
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
        case FieldKind::StringArray:
            type_ok = value.is_array()
                && std::all_of(value.begin(), value.end(),
                    [](const nlohmann::json& item) { return item.is_string(); });
            break;
        case FieldKind::Json:
            type_ok = true;
            break;
        case FieldKind::Enum:
            type_ok = false; // 上方已提前处理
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

    return { };
}

std::string server_for_client_type(std::string_view client_type)
{
    if (client_type == "Official" || client_type == "Bilibili") {
        return "CN";
    }
    if (client_type == "YoStarEN") {
        return "US";
    }
    if (client_type == "YoStarJP") {
        return "JP";
    }
    if (client_type == "YoStarKR") {
        return "KR";
    }
    if (client_type == "txwy") {
        return "ZH_TW";
    }
    return "CN";
}

namespace {

    bool has_derived_client_type(std::string_view type)
    {
        return type == "StartUp" || type == "CloseDown" || type == "Fight";
    }

    bool has_derived_server(std::string_view type)
    {
        return type == "Fight" || type == "Recruit";
    }

} // namespace

void strip_derived_task_params(std::string_view type, nlohmann::json& params)
{
    if (!params.is_object()) {
        return;
    }
    if (has_derived_client_type(type)) {
        params.erase("client_type");
    }
    if (has_derived_server(type)) {
        params.erase("server");
    }
}

nlohmann::json with_derived_task_params(std::string_view type, nlohmann::json params,
    std::string_view client_type)
{
    if (!params.is_object()) {
        params = nlohmann::json::object();
    }
    if (has_derived_client_type(type)) {
        params["client_type"] = std::string(client_type);
    }
    if (has_derived_server(type)) {
        params["server"] = server_for_client_type(client_type);
    }
    return params;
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
