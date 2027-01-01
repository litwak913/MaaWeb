// shell 目标解析与 daemon 探测契约测试：
// 只读三层解析（不写盘/不生配置）、备份只读采纳、目标 URL/token 规则、
// GET /api/status 分类、POST /api/shutdown 调用。
#include "loopback_server.h"
#include "main/options.h"
#include "main/shell_target.h"
#include "test_util.h"
#include "tray_worker.h"
#include <tuple>

#include <doctest/doctest.h>
#include <httplib.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <string>
#include <thread>

namespace {

using maaweb::test::make_doc;
using maaweb::test::read_text;
using maaweb::test::TempDir;
using maaweb::test::write_text;
using maaweb::webui::DaemonOptions;
using maaweb::webui::DaemonProbeKind;
using maaweb::webui::ListenSpec;
using maaweb::webui::ShellTarget;

ShellTarget direct_target(int port, const char* token = "")
{
    ShellTarget target;
    target.ok = true;
    target.listen = ListenSpec { "127.0.0.1", port };
    target.probe_host = "127.0.0.1";
    target.token = token;
    return target;
}

struct ProbeServer : maaweb::test::LoopbackServer {
    std::string authorization;
    std::atomic<int> calls { 0 };

    ~ProbeServer() { stop(); }

    auto reply(int status, const char* body)
    {
        return [this, status, body](const httplib::Request& req, httplib::Response& res) {
            ++calls;
            authorization = req.get_header_value("Authorization");
            res.status = status;
            res.set_content(body, "application/json");
        };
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
    CHECK(read_text(config_file) == broken);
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
        CHECK(server.calls == 1);
        CHECK(server.authorization == "Bearer shutdown-token");
        CHECK(ok == (status == 202));
        CHECK(error.empty() == ok);
    }
}

TEST_CASE("probe_daemon：超时为 Failed，截断的合法 JSON 前缀不能判为 Running")
{
    ProbeServer server;
    SUBCASE("超时")
    {
        server.server.Get("/api/status", [](const auto&, auto& res) {
            std::this_thread::sleep_for(std::chrono::milliseconds(150));
            res.set_content("{}", "application/json");
        });
        server.start();
        const auto result = maaweb::webui::probe_daemon(direct_target(server.port, "secret-token"), 30);
        CHECK(result.kind == DaemonProbeKind::Failed);
        CHECK(result.detail.find("secret-token") == std::string::npos);
    }
    SUBCASE("超限")
    {
        server.server.Get("/api/status", [](const auto&, auto& res) {
            std::string json = R"({"webui_version":"0.1.0","core_mode":"stub"})";
            json.resize(256 * 1024 + 1, ' ');
            res.set_content(json, "application/json");
        });
        server.start();
        CHECK(maaweb::webui::probe_daemon(direct_target(server.port)).kind == DaemonProbeKind::Foreign);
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

TEST_CASE("托盘配置只读解析，旧配置默认退出")
{
    TempDir tmp;
    DaemonOptions options;
    options.config_path = tmp.path / "tray.json";
    auto doc = make_doc("127.0.0.1", 9527, "");
    write_text(*options.config_path, doc.dump());
    CHECK_FALSE(maaweb::webui::resolve_shell_target(options).close_to_tray);
    doc["gui"]["close_to_tray"] = true;
    write_text(*options.config_path, doc.dump());
    CHECK(maaweb::webui::resolve_shell_target(options).close_to_tray);
    CHECK(read_text(*options.config_path) == doc.dump());
}

TEST_CASE("托盘状态与子进程归属")
{
    using namespace maaweb::webui;
    for (auto [status, body, queue] : std::initializer_list<std::tuple<int, const char*, QueueState>> {
             { 503, R"({"error":"core_not_ready"})", QueueState::Unknown },
             { 200, R"({"webui_version":"1","core_mode":"stub","starting":false,"running":false})", QueueState::Idle },
             { 200, R"({"webui_version":"1","core_mode":"stub","starting":true,"running":false})", QueueState::Active },
             { 200, R"({"webui_version":"1","core_mode":"stub","starting":false,"running":true})", QueueState::Active },
             { 200, R"({"webui_version":"1","core_mode":"stub","starting":null,"running":true})", QueueState::Unknown } }) {
        ProbeServer server;
        server.server.Get("/api/status", [&](auto& req, auto& res) {
            res.set_header("X-MaaWeb-Pid", "123");
            server.reply(status, body)(req, res);
        });
        server.start();
        auto result = probe_daemon(direct_target(server.port));
        CHECK(result.queue == queue);
        CHECK(result.matches_child(123));
        CHECK_FALSE(result.matches_child(124));
        result.pid.clear();
        CHECK_FALSE(result.matches_child(123));
    }
}

TEST_CASE("托盘启停使用空请求体、认证且失败不重试")
{
    struct Case {
        bool start;
        int code;
        const char* body;
        const char* error;
    };
    const Case cases[] = {
        { true, 202, R"({"started":true})", "" },
        { true, 202, R"({"started":false,"connecting":true})", "" },
        { false, 202, R"({"stopping":true,"cancelled":true})", "" },
        { true, 401, "{}", "unauthorized" },
        { false, 409, R"({"error":"not_running"})", "not_running" },
        { true, 502, "{}", "core_failed" },
        { true, 503, "{}", "core_not_ready" },
        { false, 202, "not json", "invalid" },
        { true, 202, "{}", "invalid" }
    };
    for (auto [start, code, body, error] : cases) {
        ProbeServer server;
        std::atomic<bool> empty { false };
        server.server.Post(start ? "/api/start" : "/api/stop", [&](auto& req, auto& res) {
            empty = req.body.empty();
            server.reply(code, body)(req, res);
        });
        server.start();
        auto target = direct_target(server.port, "tray");
        auto result = start ? request_daemon_start(target) : request_daemon_stop(target);
        server.stop();
        CHECK(result == error);
        CHECK(server.calls == 1);
        CHECK(empty.load());
        CHECK(server.authorization == "Bearer tray");
    }
}

TEST_CASE("托盘串行控制，提交时禁用两项，完成后立即刷新")
{
    using maaweb::test::eventually_true;
    ProbeServer server;
    std::atomic<bool> active { false };
    std::atomic<int> starts { 0 };
    server.server.Get("/api/status", [&](const auto&, auto& res) {
        res.set_content(active.load()
                ? R"({"webui_version":"1","core_mode":"stub","running":false,"starting":true})"
                : R"({"webui_version":"1","core_mode":"stub","running":false,"starting":false})",
            "application/json");
    });
    server.server.Post("/api/start", [&](const auto&, auto& res) {
        ++starts;
        std::this_thread::sleep_for(std::chrono::milliseconds(80));
        active = true;
        res.status = 202;
        res.set_content(R"({"connecting":true})", "application/json");
    });
    server.server.Post("/api/stop", [&](const auto&, auto& res) {
        active = false;
        res.status = 202;
        res.set_content(R"({"stopping":true})", "application/json");
    });
    server.start();
    maaweb::entry::TrayWorker worker(direct_target(server.port));
    REQUIRE(eventually_true([&] { return worker.state().can_start; }));
    worker.submit(true);
    worker.submit(true);
    const auto busy = worker.state();
    CHECK_FALSE(busy.can_start);
    CHECK_FALSE(busy.can_stop);
    REQUIRE(eventually_true([&] { return worker.state().can_stop; }, std::chrono::seconds(1)));
    CHECK(starts == 1);
    worker.submit(false);
    CHECK(eventually_true([&] { return worker.state().can_start; }, std::chrono::seconds(1)));
}
