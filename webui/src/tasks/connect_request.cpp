#include "tasks/connect_request.h"

#include "config/config_store.h"
#include "core/maa_core_adapter.h"

#include <spdlog/spdlog.h>

#include <cctype>

namespace maaweb::webui::tasks {

namespace {

    std::string trim_copy(std::string_view input)
    {
        std::size_t begin = 0;
        while (begin < input.size()
            && std::isspace(static_cast<unsigned char>(input[begin]))) {
            ++begin;
        }
        std::size_t end = input.size();
        while (end > begin && std::isspace(static_cast<unsigned char>(input[end - 1]))) {
            --end;
        }
        return std::string(input.substr(begin, end - begin));
    }

    std::optional<std::string> trimmed_string_field(
        const nlohmann::json& object, const char* key)
    {
        const auto it = object.find(key);
        if (it == object.end() || !it->is_string()) {
            return std::nullopt;
        }
        std::string value = trim_copy(it->get_ref<const std::string&>());
        if (value.empty()) {
            return std::nullopt;
        }
        return value;
    }

} // namespace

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
    if (request.extras) {
        if (!request.extras->is_object()
            || !core_adapter.set_connection_extras(request.touch_mode, *request.extras)) {
            spdlog::warn("连接 extras 无效或被 core 拒绝（touch_mode={}）",
                request.touch_mode);
            return ConnectSubmitError::InvalidExtras;
        }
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

std::optional<ConnectRequest> saved_connect_request(const nlohmann::json& config_doc)
{
    if (!config_doc.is_object()) {
        return std::nullopt;
    }
    const auto conn_it = config_doc.find("connection");
    if (conn_it == config_doc.end() || !conn_it->is_object()) {
        return std::nullopt;
    }
    const nlohmann::json& conn = *conn_it;
    const auto adb_path = trimmed_string_field(conn, "adb_path");
    const auto address = trimmed_string_field(conn, "address");
    if (!adb_path || !address) {
        return std::nullopt;
    }
    ConnectRequest request;
    request.adb_path = *adb_path;
    request.address = *address;
    // 客户端类型只来自全局游戏设置（旧配置回退读取 connection.client_type）
    request.client_type = config::doc_client_type(config_doc);
    if (const auto touch = trimmed_string_field(conn, "touch_mode")) {
        request.touch_mode = *touch;
    }
    if (const auto cfg = trimmed_string_field(conn, "config")) {
        request.config = *cfg;
    }
    if (const auto extras = conn.find("extras"); extras != conn.end() && !extras->is_null()) {
        if (!extras->is_object()) {
            spdlog::warn("配置 connection.extras 不是对象，无法用于自动连接");
            return std::nullopt;
        }
        if (!extras->empty()) {
            request.extras = *extras;
        }
    }
    return request;
}

} // namespace maaweb::webui::tasks
