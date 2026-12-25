#pragma once

#include "core/maa_core_adapter.h"

#include <optional>
#include <string>

#include <nlohmann/json.hpp>

namespace maaweb::webui::core {
class MaaCoreAdapter;
}

namespace maaweb::webui::tasks {

// 一次连接编排的输入（/api/connect 请求体与配置 connection 块共用同一结构）。
struct ConnectRequest {
    std::string adb_path;
    std::string address;
    std::string client_type;
    std::string touch_mode = "adb";
    std::string config = "General";
    // 空 = 不调用 set_connection_extras；非空须为对象
    std::optional<nlohmann::json> extras;
};

enum class ConnectSubmitError {
    None,
    InvalidTouchMode,
    InvalidExtras,
    SubmitFailed,
};

// "先选项后连接"编排（001 接口节）：TouchMode / ClientType 实例选项 → 可选 extras
// → async_connect。client_type 设置被 core 拒绝仅告警不中止（沿用 /api/connect 语义）。
ConnectSubmitError submit_connect_request(core::MaaCoreAdapter& core_adapter,
    const ConnectRequest& request, core::AsyncCallId& call_id);

// 从配置文档读取 connection 块为自动连接请求：
// adb_path / address 必填（trim 后非空），touch_mode 缺省 "adb"，
// config 缺省 "General"；extras 仅在为非空对象时透传；client_type 由全局
// 游戏设置（config::doc_client_type）生成，不再从 connection.client_type 独立读取。
// 配置缺失或结构非法返回 nullopt（调用方映射 connection_not_configured）。
std::optional<ConnectRequest> saved_connect_request(const nlohmann::json& config_doc);

} // namespace maaweb::webui::tasks
