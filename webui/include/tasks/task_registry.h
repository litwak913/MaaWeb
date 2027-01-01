#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json.hpp>

namespace maaweb::webui::tasks {

// 字段描述符种类：覆盖前端表单与字段级校验需要的
// 全部形态；嵌套结构统一走 Json（前端用原始 JSON 编辑器）。
enum class FieldKind {
    String,
    Int,
    Number,
    Bool,
    Enum,
    StringArray,
    Json, // 仅校验外层容器与 default_value 同为数组或同为对象
};

// 单字段描述（对齐 AsstAppendTask 已知参数）
struct FieldSpec {
    std::string_view name;
    FieldKind kind = FieldKind::String;
    bool required = false;
    nlohmann::json default_value;
    std::vector<nlohmann::json> enum_values;
    std::optional<double> min_value;
    std::optional<double> max_value;
    // 运行中热更新时该字段是否实际生效（保守元数据，事实来源为 core 的 set_params；
    // 未显式声明的字段默认仅下次启动生效）
    bool runtime_editable = false;
    // 仅对 core 要求键存在的可选字段，在校验前补入默认值。
    bool fill_default = false;
};

// 派发与规范化时的全局上下文：客户端类型与连接模式（PC）决定 StartUp 等字段是否发送。
struct TaskContext {
    std::string client_type = "Official";
    bool pc_connection = false;
};

// 任务类型描述：type 类型名与 AsstAppendTask 的 type 字符串一致；
// label_key 对齐 MaaWpfGui 的 WPF 本地化键名。
struct TaskTypeSpec {
    std::string_view type;
    std::string label_key;
    std::vector<FieldSpec> fields;
    // core 是否接受任务运行中 set_params（任务级限制；字段级见 runtime_editable）
    bool runtime_params_supported = false;
};

// 按 core::kTaskTypes 的顺序提供任务描述符。
const std::vector<TaskTypeSpec>& task_types();

// 未命中返回 nullptr。空字符串视为未知类型。
const TaskTypeSpec* find_task_type(std::string_view type);

// 派发前注入/覆盖派生字段（不修改其余任务参数；params 须为对象）。
// gui 可选：StartUp 的账号切换开关存于 gui.startup.account_switch_enabled。
void apply_derived_task_params(std::string_view type, nlohmann::json& params,
    const TaskContext& context, const nlohmann::json* gui = nullptr);
// 兼容旧调用：非 PC 连接、无 gui。
void apply_derived_task_params(std::string_view type, nlohmann::json& params,
    std::string_view client_type);

// 字段级参数校验结果（params 必须是对象；未知字段透传不校验）
struct ParamFailure {
    bool ok = true;
    std::string field; // 形如 "params.times"；params 本身非法时为 "params"
    std::string reason; // invalid_type / missing_field / invalid_field / invalid_range
};

// 补齐 core 要求的键，校验并移除全局派生字段。
// context 用于按连接模式/客户端门控 StartUp 的账号与启动客户端字段。
ParamFailure normalize_task_params(const TaskTypeSpec& spec, nlohmann::json& params,
    const TaskContext& context = TaskContext { });

// GET /api/tasks/types 响应体 {"types":[...]}：含 type / label_key /
// runtime_params_supported / fields[]；每个字段含 runtime_editable。
// fields[] 为空表示该类型由前端用原始 JSON 对象编辑器（其余 12 型）。
nlohmann::json describe_task_types();

} // namespace maaweb::webui::tasks
