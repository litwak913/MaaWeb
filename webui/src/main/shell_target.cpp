#include "main/shell_target.h"

#include "config/config_store.h"
#include "main/paths.h"

#include <httplib.h>
#include <nlohmann/json.hpp>

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <string>
#include <string_view>

namespace maaweb::webui {

namespace {

    bool is_loopback_host(std::string_view host)
    {
        return host == "127.0.0.1" || host == "::1" || host == "localhost";
    }

    // 壳侧探测目标：通配监听映射到本机回环地址；显式 host 原样使用。
    std::string shell_connect_host(std::string_view listen_host)
    {
        if (listen_host.empty() || listen_host == "0.0.0.0")
            return "127.0.0.1";
        if (listen_host == "::")
            return "::1";
        return std::string { listen_host };
    }

    std::string url_host(std::string_view host)
    {
        if (host.find(':') != std::string_view::npos)
            return "[" + std::string { host } + "]";
        return std::string { host };
    }

    std::string percent_encode(std::string_view text)
    {
        static constexpr char kHex[] = "0123456789ABCDEF";
        std::string out;
        out.reserve(text.size());
        for (const char ch : text) {
            const auto byte = static_cast<unsigned char>(ch);
            const bool unreserved = (byte >= 'A' && byte <= 'Z') || (byte >= 'a' && byte <= 'z')
                || (byte >= '0' && byte <= '9') || byte == '-' || byte == '.' || byte == '_'
                || byte == '~';
            if (unreserved) {
                out.push_back(static_cast<char>(byte));
            } else {
                out.push_back('%');
                out.push_back(kHex[byte >> 4]);
                out.push_back(kHex[byte & 0x0F]);
            }
        }
        return out;
    }

    httplib::Headers auth_headers(const ShellTarget& target)
    {
        httplib::Headers headers;
        if (!target.token.empty()) {
            headers.emplace("Authorization", "Bearer " + target.token);
        }
        return headers;
    }

    void configure_timeouts(httplib::Client& client, int timeout_ms)
    {
        const auto timeout = std::chrono::milliseconds(timeout_ms > 0 ? timeout_ms : 1);
        client.set_connection_timeout(timeout);
        client.set_read_timeout(timeout);
        client.set_write_timeout(timeout);
    }

} // namespace

ShellTarget resolve_shell_target(const DaemonOptions& options)
{
    ShellTarget target;
    const std::filesystem::path exe = executable_path();
    if (exe.empty()) {
        target.error = "无法定位可执行文件路径";
        return target;
    }
    const std::filesystem::path data_dir = exe.parent_path();
    const std::filesystem::path config_file
        = options.config_path.value_or(data_dir / "config" / "maaweb.json");

    const config::ReadonlyConfig peek = config::read_config_readonly(config_file);
    if (!peek.ok) {
        target.error = "配置读取失败: " + peek.error;
        return target;
    }

    const nlohmann::json empty_doc = nlohmann::json::object();
    const nlohmann::json& doc = peek.exists ? peek.doc : empty_doc;
    target.listen = config::resolve_listen(options.listen, doc);
    target.token = config::resolve_token(options.token, doc);
    target.probe_host = shell_connect_host(target.listen.host);

    const std::string host_port
        = url_host(target.probe_host) + ":" + std::to_string(target.listen.port);
    target.base_url = "http://" + host_port;
    target.window_url = target.base_url + "/";
    if (!is_loopback_host(target.probe_host) && !target.token.empty()) {
        target.window_url += "?token=" + percent_encode(target.token);
    }
    target.ok = true;
    return target;
}

DaemonProbeResult probe_daemon(const ShellTarget& target, int timeout_ms)
{
    DaemonProbeResult result;
    httplib::Client client { target.probe_host, target.listen.port };
    configure_timeouts(client, timeout_ms);
    const httplib::Result res = client.Get("/api/status", auth_headers(target));
    if (!res) {
        if (res.error() == httplib::Error::Connection) {
            result.kind = DaemonProbeKind::Absent;
            result.detail = "连接被拒绝（端口 " + std::to_string(target.listen.port) + " 无服务）";
        } else {
            result.kind = DaemonProbeKind::Failed;
            result.detail = "探测 daemon 失败: " + httplib::to_string(res.error());
        }
        return result;
    }

    result.status = res->status;
    if (res->status == httplib::StatusCode::Unauthorized_401
        || res->status == httplib::StatusCode::Forbidden_403) {
        result.kind = DaemonProbeKind::Unauthorized;
        result.detail = "daemon 拒绝访问（HTTP " + std::to_string(res->status) + "，token 不匹配）";
        return result;
    }

    const nlohmann::json body
        = nlohmann::json::parse(res->body, nullptr, /*allow_exceptions=*/false);
    if (res->status == httplib::StatusCode::OK_200) {
        if (body.is_discarded() || !body.is_object()) {
            result.kind = DaemonProbeKind::Foreign;
            result.detail = "端口 " + std::to_string(target.listen.port) + " 返回非 MaaWeb JSON";
            return result;
        }
        const auto version = body.find("webui_version");
        const auto mode = body.find("core_mode");
        if (version == body.end() || !version->is_string() || mode == body.end()
            || !mode->is_string()) {
            result.kind = DaemonProbeKind::Foreign;
            result.detail = "端口 " + std::to_string(target.listen.port) + " 上的服务不是 MaaWeb daemon";
            return result;
        }
        result.kind = DaemonProbeKind::Running;
        result.webui_version = version->get<std::string>();
        result.core_mode = mode->get<std::string>();
        return result;
    }

    if (res->status == httplib::StatusCode::ServiceUnavailable_503 && !body.is_discarded()
        && body.is_object()) {
        const auto error = body.find("error");
        if (error != body.end() && error->is_string() && error->get<std::string>() == "core_not_ready") {
            result.kind = DaemonProbeKind::Starting;
            result.detail = "MaaWeb daemon 已启动，core 仍在装载";
            return result;
        }
    }

    result.kind = DaemonProbeKind::Foreign;
    result.detail = "端口 " + std::to_string(target.listen.port) + " 上的服务不是 MaaWeb daemon（HTTP "
        + std::to_string(res->status) + "）";
    return result;
}

bool request_daemon_shutdown(const ShellTarget& target, int timeout_ms, std::string* error)
{
    httplib::Client client { target.probe_host, target.listen.port };
    configure_timeouts(client, timeout_ms);
    const httplib::Result res = client.Post("/api/shutdown", auth_headers(target));
    if (!res) {
        if (error != nullptr) {
            *error = "请求 daemon 停机失败: " + httplib::to_string(res.error());
        }
        return false;
    }
    if (res->status < 200 || res->status >= 300) {
        if (error != nullptr) {
            *error = "daemon 拒绝停机请求（HTTP " + std::to_string(res->status) + "）";
        }
        return false;
    }
    return true;
}

} // namespace maaweb::webui
