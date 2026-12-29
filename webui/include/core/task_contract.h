#pragma once

#include <string_view>

#include <nlohmann/json.hpp>

namespace maaweb::webui::core {

// Assistant::append_task 的发布类型（不含 Debug），顺序即 /api/tasks/types 声明序。
inline constexpr std::string_view kTaskTypes[] = {
    "StartUp",
    "CloseDown",
    "Fight",
    "Award",
    "Mall",
    "Infrast",
    "Recruit",
    "Roguelike",
    "Copilot",
    "SSSCopilot",
    "ParadoxCopilot",
    "SingleStep",
    "VideoRecognition",
    "Depot",
    "OperBox",
    "Reclamation",
    "StrongholdProtocol",
    "SwitchTheme",
    "Custom",
    "OperProgress",
};

// 借用调用方的对象；空参数共用只读空对象，其他输入返回 nullptr。
inline const nlohmann::json* normalize_params_object(const nlohmann::json& params)
{
    static const auto empty = nlohmann::json::object();
    if (params.is_null() || params.is_discarded()) {
        return &empty;
    }
    return params.is_object() ? &params : nullptr;
}

} // namespace maaweb::webui::core
