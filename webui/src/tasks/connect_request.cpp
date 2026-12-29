#include "tasks/connect_request.h"

#include "config/config_store.h"

#include <spdlog/spdlog.h>

#include <utility>

namespace maaweb::webui::tasks {

ConnectParseError parse_connect_request(const nlohmann::json& fields,
    const nlohmann::json& config_doc, ConnectRequest& out)
{
    // 缺席或全空白保留 ConnectRequest 的默认值；显式非字符串一律拒绝。
    const auto read_string = [&](const char* key, std::string& value) {
        const auto it = fields.find(key);
        if (it == fields.end()) {
            return true;
        }
        if (!it->is_string()) {
            return false;
        }
        const auto& raw = it->get_ref<const std::string&>();
        constexpr const char* spaces = " \t\r\n\f\v";
        const auto first = raw.find_first_not_of(spaces);
        if (first != std::string::npos) {
            value.assign(raw, first, raw.find_last_not_of(spaces) - first + 1);
        }
        return true;
    };
    ConnectRequest request;
    if (!read_string("adb_path", request.adb_path) || request.adb_path.empty()
        || !read_string("address", request.address) || request.address.empty()) {
        return ConnectParseError::MissingField;
    }
    if (!read_string("touch_mode", request.touch_mode)) {
        return ConnectParseError::InvalidTouchMode;
    }
    if (!read_string("config", request.config)) {
        return ConnectParseError::InvalidConfig;
    }
    if (const auto extras = fields.find("extras"); extras != fields.end() && !extras->is_null()) {
        if (!extras->is_object()) {
            return ConnectParseError::InvalidExtras;
        }
        if (!extras->empty()) {
            request.extras = *extras;
        }
    }
    request.client_type = config::doc_client_type(config_doc);
    out = std::move(request);
    return ConnectParseError::None;
}

std::optional<ConnectRequest> saved_connect_request(const nlohmann::json& config_doc)
{
    const auto conn = config_doc.find("connection");
    ConnectRequest request;
    if (conn == config_doc.end()
        || parse_connect_request(*conn, config_doc, request) != ConnectParseError::None) {
        return std::nullopt;
    }
    return request;
}

ConnectSubmitError submit_connect_request(core::MaaCoreAdapter& core_adapter,
    const ConnectRequest& request, core::AsyncCallId& call_id)
{
    call_id = core::kInvalidAsyncCallId;
    if (!core_adapter.set_instance_option(
            core::InstanceOptionKey::TouchMode, request.touch_mode)) {
        spdlog::warn("无效触控模式: touch_mode={}", request.touch_mode);
        return ConnectSubmitError::InvalidTouchMode;
    }
    if (!core_adapter.set_instance_option(
            core::InstanceOptionKey::ClientType, request.client_type)) {
        spdlog::warn("设置 client_type 选项被 core 拒绝: client_type={}", request.client_type);
    }
    if (request.extras && !core_adapter.set_connection_extras(request.touch_mode, *request.extras)) {
        spdlog::warn("连接 extras 被 core 拒绝（touch_mode={}）", request.touch_mode);
        return ConnectSubmitError::InvalidExtras;
    }
    const core::AsyncCallId id = core_adapter.async_connect(
        core::ConnectParams { request.adb_path, request.address, request.config });
    if (id <= core::kInvalidAsyncCallId) {
        spdlog::warn("提交 core 连接失败: address={} adb_path={}", request.address,
            request.adb_path);
        return ConnectSubmitError::SubmitFailed;
    }
    call_id = id;
    return ConnectSubmitError::None;
}

} // namespace maaweb::webui::tasks
