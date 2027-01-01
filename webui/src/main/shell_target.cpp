#include "main/shell_target.h"

#include "config/config_store.h"
#include "main/paths.h"
#include "net/http_client.h"

#include <nlohmann/json.hpp>

#include <algorithm>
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
            const unsigned int byte = static_cast<unsigned char>(ch);
            const bool unreserved = (byte >= 'A' && byte <= 'Z') || (byte >= 'a' && byte <= 'z')
                || (byte >= '0' && byte <= '9') || byte == '-' || byte == '.' || byte == '_'
                || byte == '~';
            if (unreserved) {
                out.push_back(static_cast<char>(byte));
            } else {
                out.push_back('%');
                out.push_back(kHex[byte >> 4u]);
                out.push_back(kHex[byte & 0x0Fu]);
            }
        }
        return out;
    }

    net::HttpResponse daemon_request(const ShellTarget& target, int timeout_ms, const char* method, const char* path, const std::stop_token& stop = { }, unsigned long pid = 0)
    {
        net::HttpRequest request;
        request.method = method;
        request.url = "http://" + url_host(target.probe_host) + ":" + std::to_string(target.listen.port) + path;
        request.connect_timeout_ms = request.total_timeout_ms = std::max(timeout_ms, 1);
        request.use_environment_proxy = false;
        if (!target.token.empty())
            request.headers.emplace_back("Authorization", "Bearer " + target.token);
        if (pid)
            request.headers.emplace_back("X-MaaWeb-Expected-Pid", std::to_string(pid));
        return net::CurlHttpClient { }.send(request, stop);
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
    if (doc.contains("gui") && doc["gui"].is_object())
        target.close_to_tray = doc["gui"].contains("close_to_tray") && doc["gui"]["close_to_tray"] == true;
    target.listen = config::resolve_listen(options.listen, doc);
    target.token = config::resolve_token(options.token, doc);
    target.probe_host = shell_connect_host(target.listen.host);

    const std::string host_port
        = url_host(target.probe_host) + ":" + std::to_string(target.listen.port);
    target.window_url = "http://" + host_port + "/";
    if (!is_loopback_host(target.probe_host) && !target.token.empty()) {
        target.window_url += "?token=" + percent_encode(target.token);
    }
    target.ok = true;
    return target;
}

DaemonProbeResult probe_daemon(const ShellTarget& target, int timeout_ms, const std::stop_token& stop)
{
    DaemonProbeResult result;
    const auto res = daemon_request(target, timeout_ms, "GET", "/api/status", stop);
    for (const auto& [key, value] : res.headers)
        if (key == "x-maaweb-pid")
            result.pid = value;
    if (!res.transport_ok) {
        if (res.error_kind == net::HttpError::Connection) {
            result.kind = DaemonProbeKind::Absent;
            result.detail = "连接被拒绝（端口 " + std::to_string(target.listen.port) + " 无服务）";
        } else {
            result.kind = DaemonProbeKind::Failed;
            result.detail = "探测 daemon 失败: " + res.error;
        }
        return result;
    }

    if (res.status == 401 || res.status == 403) {
        result.kind = DaemonProbeKind::Unauthorized;
        result.detail = "daemon 拒绝访问（HTTP " + std::to_string(res.status) + "，token 不匹配）";
        return result;
    }

    if (res.body_truncated) {
        result.kind = DaemonProbeKind::Foreign;
        result.detail = "端口 " + std::to_string(target.listen.port) + " 返回的状态响应过大";
        return result;
    }
    const nlohmann::json body
        = nlohmann::json::parse(res.body, nullptr, /*allow_exceptions=*/false);
    if (res.status == 200) {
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
        if (body.contains("running") && body["running"].is_boolean()
            && body.contains("starting") && body["starting"].is_boolean())
            result.queue = body["running"] == true || body["starting"] == true ? QueueState::Active : QueueState::Idle;
        result.kind = DaemonProbeKind::Running;
        return result;
    }

    if (res.status == 503 && body.is_object()) {
        const auto error = body.find("error");
        if (error != body.end() && error->is_string() && error->get<std::string>() == "core_not_ready") {
            result.kind = DaemonProbeKind::Starting;
            result.detail = "MaaWeb daemon 已启动，core 仍在装载";
            return result;
        }
    }

    result.kind = DaemonProbeKind::Foreign;
    result.detail = "端口 " + std::to_string(target.listen.port) + " 上的服务不是 MaaWeb daemon（HTTP "
        + std::to_string(res.status) + "）";
    return result;
}

static std::string control(const ShellTarget& target, bool start, const std::stop_token& stop)
{
    const auto res = daemon_request(target, start ? 10000 : 3000, "POST", start ? "/api/start" : "/api/stop", stop);
    if (!res.transport_ok)
        return res.error_kind == net::HttpError::Timeout ? "timeout" : "offline";
    if (res.status == 401 || res.status == 403)
        return "unauthorized";
    if (res.body_truncated)
        return "invalid";
    auto body = nlohmann::json::parse(res.body, nullptr, false);
    if (res.status == 202 && body.is_object()) {
        if (start ? (body["started"] == true || body["connecting"] == true) : body["stopping"] == true)
            return { };
    }
    if (body.is_object() && body.contains("error"))
        for (auto key : { "connection_not_configured", "no_enabled_tasks", "no_runnable_tasks", "task_running", "not_running", "connect_submit_failed" })
            if (body["error"] == key)
                return key;
    switch (res.status) {
    case 409:
        return "conflict";
    case 502:
        return "core_failed";
    case 503:
        return "core_not_ready";
    default:
        return "invalid";
    }
}

std::string request_daemon_start(const ShellTarget& target, const std::stop_token& stop)
{
    return control(target, true, stop);
}
std::string request_daemon_stop(const ShellTarget& target, const std::stop_token& stop)
{
    return control(target, false, stop);
}

bool request_daemon_shutdown(const ShellTarget& target, int timeout_ms, std::string* error, unsigned long expected_pid)
{
    const auto res = daemon_request(target, timeout_ms, "POST", "/api/shutdown", { }, expected_pid);
    if (!res.transport_ok) {
        if (error != nullptr) {
            *error = "请求 daemon 停机失败: " + res.error;
        }
        return false;
    }
    if (res.status < 200 || res.status >= 300) {
        if (error != nullptr) {
            *error = "daemon 拒绝停机请求（HTTP " + std::to_string(res.status) + "）";
        }
        return false;
    }
    return true;
}

} // namespace maaweb::webui
