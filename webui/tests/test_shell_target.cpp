// M4 shell 目标解析与 daemon 探测契约测试：
// 只读三层解析（不写盘/不生配置）、备份只读采纳、目标 URL/token 规则、
// GET /api/status 分类、POST /api/shutdown 调用。
#include "config/config_store.h"
#include "main/options.h"
#include "main/shell_target.h"

#include <doctest/doctest.h>
#include <httplib.h>
#include <nlohmann/json.hpp>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <thread>

namespace {

namespace cfg = maaweb::webui::config;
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

ShellTarget direct_target(int port)
{
    ShellTarget target;
    target.ok = true;
    target.listen = ListenSpec { "127.0.0.1", port };
    target.probe_host = "127.0.0.1";
    target.base_url = "http://127.0.0.1:" + std::to_string(port);
    target.window_url = target.base_url + "/";
    return target;
}

struct ProbeServer {
    httplib::Server server;
    int port = 0;
    std::thread thread;

    ProbeServer()
    {
        port = server.bind_to_any_port("127.0.0.1");
    }
    ~ProbeServer() { stop(); }

    void start()
    {
        thread = std::thread([this] { server.listen_after_bind(); });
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
    CHECK(target.base_url == "http://127.0.0.1:9527");
    CHECK(target.window_url == "http://127.0.0.1:9527/");
    CHECK_FALSE(std::filesystem::exists(config_file));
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
    CHECK(target.base_url == "http://127.0.0.1:9000");
    CHECK(target.window_url == "http://127.0.0.1:9000/"); // 回环免 token，不带查询串

    // CLI 显式覆盖配置
    options.listen = ListenSpec { "127.0.0.1", 9123 };
    options.token = "cli-token";
    target = maaweb::webui::resolve_shell_target(options);
    REQUIRE(target.ok);
    CHECK(target.listen == ListenSpec { "127.0.0.1", 9123 });
    CHECK(target.token == "cli-token");
    CHECK(target.base_url == "http://127.0.0.1:9123");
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
    CHECK(target.base_url == "http://10.0.0.5:8080");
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

TEST_CASE("read_config_readonly：缺失 ok=true exists=false 且不落盘")
{
    TempDir tmp;
    const auto config_file = tmp.path / "nested" / "maaweb.json";
    const cfg::ReadonlyConfig peek = cfg::read_config_readonly(config_file);
    CHECK(peek.ok);
    CHECK_FALSE(peek.exists);
    CHECK_FALSE(std::filesystem::exists(config_file.parent_path()));
}

TEST_CASE("probe_daemon：Running / Starting / Foreign / Unauthorized / Absent")
{
    {
        ProbeServer server;
        server.server.Get("/api/status", [](const httplib::Request&, httplib::Response& res) {
            res.set_content(nlohmann::json {
                                { "webui_version", "0.1.0" }, { "core_mode", "stub" } }
                                .dump(),
                "application/json");
        });
        server.start();
        const auto result = maaweb::webui::probe_daemon(direct_target(server.port), 500);
        CHECK(result.kind == DaemonProbeKind::Running);
        CHECK(result.webui_version == "0.1.0");
        CHECK(result.core_mode == "stub");
    }
    {
        ProbeServer server;
        server.server.Get("/api/status", [](const httplib::Request&, httplib::Response& res) {
            res.status = 503;
            res.set_content(R"({"error":"core_not_ready"})", "application/json");
        });
        server.start();
        const auto result = maaweb::webui::probe_daemon(direct_target(server.port), 500);
        CHECK(result.kind == DaemonProbeKind::Starting);
    }
    {
        ProbeServer server;
        server.server.Get("/api/status", [](const httplib::Request&, httplib::Response& res) {
            res.set_content("<html>not maaweb</html>", "text/html");
        });
        server.start();
        const auto result = maaweb::webui::probe_daemon(direct_target(server.port), 500);
        CHECK(result.kind == DaemonProbeKind::Foreign);
    }
    {
        ProbeServer server;
        server.server.Get("/api/status", [](const httplib::Request&, httplib::Response& res) {
            res.status = 401;
            res.set_content(R"({"error":"unauthorized"})", "application/json");
        });
        server.start();
        const auto result = maaweb::webui::probe_daemon(direct_target(server.port), 500);
        CHECK(result.kind == DaemonProbeKind::Unauthorized);
    }
    {
        ProbeServer server;
        server.start();
        const int closed_port = server.port;
        server.stop();
        const auto result = maaweb::webui::probe_daemon(direct_target(closed_port), 500);
        CHECK(result.kind == DaemonProbeKind::Absent);
    }
}

TEST_CASE("request_daemon_shutdown：POST /api/shutdown 成功与失败")
{
    {
        ProbeServer server;
        std::atomic<bool> called { false };
        server.server.Post("/api/shutdown", [&called](const httplib::Request&, httplib::Response& res) {
            called = true;
            res.status = 202;
            res.set_content(R"({"shutting_down":true})", "application/json");
        });
        server.start();
        std::string error;
        CHECK(maaweb::webui::request_daemon_shutdown(direct_target(server.port), 500, &error));
        CHECK(called.load());
    }
    {
        ProbeServer server;
        server.start();
        const int closed_port = server.port;
        server.stop();
        std::string error;
        CHECK_FALSE(maaweb::webui::request_daemon_shutdown(direct_target(closed_port), 500, &error));
        CHECK_FALSE(error.empty());
    }
}
