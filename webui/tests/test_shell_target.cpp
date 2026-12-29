// M4 shell 目标解析与 daemon 探测契约测试：
// 只读三层解析（不写盘/不生配置）、备份只读采纳、目标 URL/token 规则、
// GET /api/status 分类、POST /api/shutdown 调用。
#include "main/options.h"
#include "main/shell_target.h"

#include <doctest/doctest.h>
#include <httplib.h>
#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <thread>

namespace {

using maaweb::webui::DaemonOptions;
using maaweb::webui::DaemonProbeKind;
using maaweb::webui::ListenSpec;
using maaweb::webui::ShellTarget;

std::filesystem::path make_temp_dir()
{
    static int counter = 0;
    const auto dir = std::filesystem::temp_directory_path()
        / ("maaweb-shell-test-" + std::to_string(std::random_device { }()) + "-"
            + std::to_string(++counter));
    std::filesystem::create_directories(dir);
    return dir;
}

struct TempDir {
    std::filesystem::path path;
    TempDir()
        : path(make_temp_dir())
    {
    }
    ~TempDir()
    {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
};

void write_text(const std::filesystem::path& path, const std::string& content)
{
    std::ofstream out { path, std::ios::binary | std::ios::trunc };
    out << content;
}

nlohmann::json make_doc(const char* host, int port, const char* token)
{
    return nlohmann::json {
        { "version", 1 },
        { "listen", { { "host", host }, { "port", port }, { "token", token } } },
    };
}

ShellTarget direct_target(int port, const char* token = "")
{
    ShellTarget target;
    target.ok = true;
    target.listen = ListenSpec { "127.0.0.1", port };
    target.probe_host = "127.0.0.1";
    target.token = token;
    return target;
}

struct ProbeServer {
    httplib::Server server;
    const int port = server.bind_to_any_port("127.0.0.1");
    std::thread thread;
    std::string authorization;

    ~ProbeServer() { stop(); }

    auto reply(int status, const char* body)
    {
        return [this, status, body](const httplib::Request& req, httplib::Response& res) {
            authorization = req.get_header_value("Authorization");
            res.status = status;
            res.set_content(body, "application/json");
        };
    }

    void start()
    {
        REQUIRE(port > 0);
        thread = std::thread([this] { server.listen_after_bind(); });
        server.wait_until_ready();
    }
    void stop()
    {
        server.stop();
        if (thread.joinable())
            thread.join();
    }
};

} // namespace

TEST_CASE("resolve_shell_target：配置缺失用默认且不创建文件")
{
    TempDir tmp;
    const auto config_file = tmp.path / "config" / "maaweb.json";
    DaemonOptions options;
    options.config_path = config_file;

    const ShellTarget target = maaweb::webui::resolve_shell_target(options);
    REQUIRE(target.ok);
    CHECK(target.listen == ListenSpec { "127.0.0.1", 9527 });
    CHECK(target.token.empty());
    CHECK(target.probe_host == "127.0.0.1");
    CHECK(target.window_url == "http://127.0.0.1:9527/");
    CHECK_FALSE(std::filesystem::exists(config_file.parent_path()));
}

TEST_CASE("resolve_shell_target：三层优先级与通配地址映射")
{
    TempDir tmp;
    const auto config_file = tmp.path / "maaweb.json";
    write_text(config_file, make_doc("0.0.0.0", 9000, "cfg-token").dump());

    DaemonOptions options;
    options.config_path = config_file;
    ShellTarget target = maaweb::webui::resolve_shell_target(options);
    REQUIRE(target.ok);
    CHECK(target.listen == ListenSpec { "0.0.0.0", 9000 });
    CHECK(target.token == "cfg-token");
    CHECK(target.probe_host == "127.0.0.1");
    CHECK(target.window_url == "http://127.0.0.1:9000/"); // 回环免 token，不带查询串

    // CLI 显式覆盖配置
    options.listen = ListenSpec { "127.0.0.1", 9123 };
    options.token = "cli-token";
    target = maaweb::webui::resolve_shell_target(options);
    REQUIRE(target.ok);
    CHECK(target.listen == ListenSpec { "127.0.0.1", 9123 });
    CHECK(target.token == "cli-token");
    CHECK(target.window_url == "http://127.0.0.1:9123/");

    options.listen = ListenSpec { "::", 9123 };
    target = maaweb::webui::resolve_shell_target(options);
    REQUIRE(target.ok);
    CHECK(target.probe_host == "::1");
    CHECK(target.window_url == "http://[::1]:9123/");
}

TEST_CASE("resolve_shell_target：非回环目标窗口 URL 附编码 token")
{
    TempDir tmp;
    const auto config_file = tmp.path / "maaweb.json";
    write_text(config_file, make_doc("10.0.0.5", 8080, "a b&c").dump());

    DaemonOptions options;
    options.config_path = config_file;
    const ShellTarget target = maaweb::webui::resolve_shell_target(options);
    REQUIRE(target.ok);
    CHECK(target.probe_host == "10.0.0.5");
    CHECK(target.window_url == "http://10.0.0.5:8080/?token=a%20b%26c");
}

TEST_CASE("resolve_shell_target：损坏主文件只读采纳 .bak 且不回写")
{
    TempDir tmp;
    const auto config_file = tmp.path / "maaweb.json";
    const std::string broken = "{ broken";
    write_text(config_file, broken);
    write_text(tmp.path / "maaweb.json.bak", make_doc("127.0.0.1", 9333, "baktoken").dump());

    DaemonOptions options;
    options.config_path = config_file;
    const ShellTarget target = maaweb::webui::resolve_shell_target(options);
    REQUIRE(target.ok);
    CHECK(target.listen.port == 9333);
    CHECK(target.token == "baktoken");
    // 只读：主文件保持损坏原文，不生成/恢复
    std::ifstream in { config_file, std::ios::binary };
    const std::string content { std::istreambuf_iterator<char> { in }, std::istreambuf_iterator<char> { } };
    CHECK(content == broken);
}

TEST_CASE("resolve_shell_target：版本不支持/双坏拒启")
{
    {
        TempDir tmp;
        const auto config_file = tmp.path / "maaweb.json";
        write_text(config_file, R"({"version":2,"listen":{"host":"127.0.0.1","port":9527,"token":"x"}})");
        write_text(tmp.path / "maaweb.json.bak", make_doc("127.0.0.1", 1, "bak").dump());
        DaemonOptions options;
        options.config_path = config_file;
        const ShellTarget target = maaweb::webui::resolve_shell_target(options);
        CHECK_FALSE(target.ok);
        CHECK_FALSE(target.error.empty());
    }
    {
        TempDir tmp;
        const auto config_file = tmp.path / "maaweb.json";
        write_text(config_file, "bad");
        write_text(tmp.path / "maaweb.json.bak", "also bad");
        DaemonOptions options;
        options.config_path = config_file;
        const ShellTarget target = maaweb::webui::resolve_shell_target(options);
        CHECK_FALSE(target.ok);
    }
}

TEST_CASE("probe_daemon：按 HTTP 状态和响应体识别 daemon，按需携带 Bearer token")
{
    struct Case {
        int status;
        const char* body;
        DaemonProbeKind expected;
        const char* token = "probe-token";
    };
    const Case cases[] = {
        { 200, R"({"webui_version":"0.1.0","core_mode":"stub"})", DaemonProbeKind::Running },
        { 200, "<html>not maaweb</html>", DaemonProbeKind::Foreign },
        { 200, R"({"core_mode":"stub"})", DaemonProbeKind::Foreign },
        { 200, R"({"webui_version":"0.1.0"})", DaemonProbeKind::Foreign },
        { 503, R"({"error":"core_not_ready"})", DaemonProbeKind::Starting },
        { 503, R"({"error":"unavailable"})", DaemonProbeKind::Foreign },
        { 401, R"({"error":"unauthorized"})", DaemonProbeKind::Unauthorized, "" },
        { 403, R"({"error":"forbidden"})", DaemonProbeKind::Unauthorized },
    };
    for (const auto& [status, body, expected, token] : cases) {
        CAPTURE(status);
        CAPTURE(body);
        ProbeServer server;
        server.server.Get("/api/status", server.reply(status, body));
        server.start();
        const auto result = maaweb::webui::probe_daemon(direct_target(server.port, token), 500);
        server.stop();
        CHECK(result.kind == expected);
        CHECK(server.authorization == (*token ? "Bearer probe-token" : ""));
    }
}

TEST_CASE("request_daemon_shutdown：POST 携带 Bearer token，4xx/5xx 拒绝停机")
{
    for (int status : { 202, 403, 500 }) {
        CAPTURE(status);
        ProbeServer server;
        server.server.Post("/api/shutdown", server.reply(status, "{}"));
        server.start();
        std::string error;
        const bool ok = maaweb::webui::request_daemon_shutdown(
            direct_target(server.port, "shutdown-token"), 500, &error);
        server.stop();
        CHECK(server.authorization == "Bearer shutdown-token");
        CHECK(ok == (status == 202));
        CHECK(error.empty() == ok);
    }
}

TEST_CASE("daemon 端口关闭：探测为 Absent，停机请求失败")
{
    ProbeServer server;
    server.start();
    server.stop();
    const auto target = direct_target(server.port);
    CHECK(maaweb::webui::probe_daemon(target, 500).kind == DaemonProbeKind::Absent);
    std::string error;
    CHECK_FALSE(maaweb::webui::request_daemon_shutdown(target, 500, &error));
    CHECK_FALSE(error.empty());
}
