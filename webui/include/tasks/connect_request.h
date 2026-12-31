#pragma once

#include "core/maa_core_adapter.h"

#include <optional>
#include <string>

#include <nlohmann/json.hpp>

namespace maaweb::webui::tasks {

// 一次连接编排的输入（/api/connect 请求体与配置 connection 块共用同一结构）。
struct ConnectRequest {
    std::string adb_path;
    std::string address;
    std::string client_type;
    std::string touch_mode = "minitouch";
    std::string config = "General";
    // 仅非空对象需要下发。
    std::optional<nlohmann::json> extras;
};

enum class ConnectParseError {
    None,
    MissingField,
    InvalidTouchMode,
    InvalidConfig,
    InvalidExtras,
};

// 解析请求体或保存的 connection 块，client_type 只从配置快照读取。
ConnectParseError parse_connect_request(const nlohmann::json& fields,
    const nlohmann::json& config_doc, ConnectRequest& out);

// 保存的连接缺失或无效时返回 nullopt（调用方映射 connection_not_configured）。
std::optional<ConnectRequest> saved_connect_request(const nlohmann::json& config_doc);

enum class ConnectSubmitError {
    None,
    InvalidAdbPath,
    NotConfigured, // 自动连接缺少有效的已保存配置
    InvalidTouchMode,
    InvalidExtras,
    SubmitFailed,
};

// "先选项后连接"编排：TouchMode / ClientType 实例选项 → 可选 extras
// → async_connect。client_type 设置被 core 拒绝仅告警不中止（沿用 /api/connect 语义）。
ConnectSubmitError submit_connect_request(core::MaaCoreAdapter& core_adapter,
    const ConnectRequest& request, core::AsyncCallId& call_id);

} // namespace maaweb::webui::tasks
