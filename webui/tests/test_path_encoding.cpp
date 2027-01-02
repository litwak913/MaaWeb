#include "app/daemon_boot.h"
#include "config/config_store.h"
#include "core/core_paths.h"
#include "http/http_server.h"
#include "main/logging.h"
#include "tasks/queue_control.h"
#include "test_util.h"
#include "util/file_io.h"
#include "util/path_encoding.h"

#include <doctest/doctest.h>
#include <httplib.h>
#include <nlohmann/json.hpp>
#include <spdlog/logger.h>
#include <spdlog/spdlog.h>

#include <cstdlib>
#include <filesystem>
#include <optional>
#include <string>

namespace {

namespace app = maaweb::webui::app;
namespace cfg = maaweb::webui::config;
namespace tasks = maaweb::webui::tasks;
namespace core = maaweb::webui::core;
namespace http = maaweb::webui::http;
namespace util = maaweb::webui::util;

using maaweb::test::TempDir;
using maaweb::test::read_text;
using maaweb::test::write_text;

// 含中文（CP936 内）与 emoji（CP936 表示不了）的子路径，跨平台经 UTF-8 构造。
std::filesystem::path unicode_dir(const std::filesystem::path& root, std::string_view name)
{
    return root / util::utf8_to_path(name);
}

struct EnvPathGuard {
    explicit EnvPathGuard(const char* narrow_name, const wchar_t* wide_name)
    {
        (void)narrow_name;
        (void)wide_name;
#ifdef _WIN32
        wide_name_ = wide_name;
        if (const wchar_t* old = _wgetenv(wide_name)) {
            old_value_ = std::wstring(old);
        }
#else
        narrow_name_ = narrow_name;
        if (const char* old = std::getenv(narrow_name)) {
            old_value_ = std::string(old);
        }
#endif
    }

    ~EnvPathGuard()
    {
#ifdef _WIN32
        _wputenv_s(wide_name_.c_str(), old_value_.value_or(L"").c_str());
#else
        if (old_value_.has_value()) {
            ::setenv(narrow_name_.c_str(), old_value_->c_str(), 1);
        } else {
            ::unsetenv(narrow_name_.c_str());
        }
#endif
    }

    void set(const std::filesystem::path& value)
    {
#ifdef _WIN32
        (void)wide_name_;
        _wputenv_s(wide_name_.c_str(), value.native().c_str());
#else
        setenv(narrow_name_.c_str(), value.string().c_str(), 1);
#endif
    }

private:
#ifdef _WIN32
    std::wstring wide_name_;
    std::optional<std::wstring> old_value_;
#else
    std::string narrow_name_;
    std::optional<std::string> old_value_;
#endif
};

int free_loopback_port()
{
    for (int attempt = 0; attempt < 10; ++attempt) {
        httplib::Server probe;
        const int port = probe.bind_to_any_port("127.0.0.1");
        if (port > 0) {
            probe.stop();
            return port;
        }
    }
    return 0;
}

} // namespace

TEST_CASE("UTF-8 路径转换：中文、emoji 与空格往返不依赖 ACP")
{
    for (const char* text : {
             "config/中文配置.json",
             "D:/core/目录🚀-🛠️/子 目录",
             "带空格/普通名字.bak",
         }) {
        const auto path = util::utf8_to_path(text);
        CHECK(util::path_to_utf8(path) == std::string(text));
    }
}

TEST_CASE("非 ASCII 路径：原子写 .bak、ConfigStore 读写恢复与 probe 详情均为有效 UTF-8")
{
    TempDir tmp;
    const auto config_dir = unicode_dir(tmp.path, "配置🚀目录");
    const auto file = config_dir / "maaweb.json";

    cfg::ConfigStore store(file);
    const auto init = store.load_and_init();
    REQUIRE_MESSAGE(init.ok, init.error);
    CHECK(std::filesystem::is_regular_file(file));

    auto next = store.document();
    next["listen"]["port"] = 19527;
    const auto applied = tasks::ConfigUpdate(next).apply(store);
    REQUIRE_MESSAGE(applied.ok, applied.error);

    auto backup = file;
    backup += ".bak";
    REQUIRE(std::filesystem::is_regular_file(backup));
    CHECK(nlohmann::json::parse(read_text(backup))["listen"]["port"] == 9527);

    const auto peek = cfg::read_config_readonly(file);
    REQUIRE(peek.ok);
    CHECK(peek.doc["listen"]["port"] == 19527);

    // 构造缺件目录与缺失文件：错误详情必须可安全序列化为 UTF-8 JSON。
    const auto missing_dir = unicode_dir(tmp.path, "缺失目录🛠️");
    const auto probe = core::probe_core_dir({ missing_dir });
    CHECK_FALSE(probe.found);
    CHECK(nlohmann::json { { "detail", probe.detail } }.dump().find("缺失目录") != std::string::npos);

    // 造非 ACP 字符核心目录并命中 probe_core_dir。
    const auto core_dir = unicode_dir(tmp.path, "核心库🚀");
    std::error_code ec;
    std::filesystem::create_directories(core_dir / "resource", ec);
    REQUIRE_FALSE(ec);
    write_text(core_dir / core::kCoreLibName, "not a real dll");
    const auto hit = core::probe_core_dir({ core_dir });
    CHECK(hit.found);
    CHECK(hit.dir == core_dir);
}

TEST_CASE("非 ASCII 路径：HttpServer 静态目录挂载、JS 资源与 SPA fallback 均可用")
{
    TempDir tmp;
    const auto dist = unicode_dir(tmp.path, "前端产物🚀") / "dist";
    write_text(dist / "index.html", "<html>unicode-spa</html>");
    write_text(dist / "assets" / "app.js", "window.__unicode_ok = 1;");

    http::HttpServerConfig config;
    config.static_source = http::StaticSource::Directory;
    config.static_dirs = { dist };

    int port = 0;
    for (int attempt = 0; attempt < 10 && port <= 0; ++attempt) {
        port = free_loopback_port();
        if (port <= 0) {
            continue;
        }
        config.listen = { "127.0.0.1", port };
        auto server = std::make_unique<http::HttpServer>(config);
        if (server->start()) {
            httplib::Client client("127.0.0.1", port);
            client.set_connection_timeout(2);
            client.set_read_timeout(2);

            const auto js = client.Get("/assets/app.js");
            REQUIRE(js);
            CHECK(js->status == 200);
            CHECK(js->body == "window.__unicode_ok = 1;");

            const auto index = client.Get("/");
            REQUIRE(index);
            CHECK(index->status == 200);
            CHECK(index->body == "<html>unicode-spa</html>");

            const auto spa = client.Get("/task/schedule");
            REQUIRE(spa);
            CHECK(spa->status == 200);
            CHECK(spa->body == "<html>unicode-spa</html>");
            server->stop();
            return;
        }
    }
    FAIL("未能启动非 ASCII 静态目录测试服务器");
}

TEST_CASE("非 ASCII 路径：MAA_CORE_DIR / MAAWEB_FRONT_DIR 宽环境变量被正确读取")
{
    TempDir tmp;
    const auto core_dir = unicode_dir(tmp.path, "环境核心🚀");
    std::error_code ec;
    std::filesystem::create_directories(core_dir / "resource", ec);
    REQUIRE_FALSE(ec);
    write_text(core_dir / core::kCoreLibName, "stub");
    const auto front_dir = unicode_dir(tmp.path, "前端逃生口🛠️");
    std::filesystem::create_directories(front_dir, ec);
    REQUIRE_FALSE(ec);

    EnvPathGuard core_env("MAA_CORE_DIR", L"MAA_CORE_DIR");
    core_env.set(core_dir);
    EnvPathGuard front_env("MAAWEB_FRONT_DIR", L"MAAWEB_FRONT_DIR");
    front_env.set(front_dir);

    maaweb::webui::DaemonOptions options;
    const auto probe = app::probe_core_bootstrap(options, unicode_dir(tmp.path, "数据目录"));
    REQUIRE(probe.has_value());
    CHECK(probe->probe.found);
    CHECK(probe->probe.dir == core_dir);

    http::HttpServerConfig http_config;
    REQUIRE(app::configure_static_assets(http_config, unicode_dir(tmp.path, "数据目录")));
    REQUIRE(http_config.static_dirs.size() == 1);
    CHECK(http_config.static_dirs.front() == front_dir);
}

TEST_CASE("非 ASCII 路径：init_logging 与 init_events_log 在非 ACP 目录落盘")
{
    TempDir tmp;
    const auto data_dir = unicode_dir(tmp.path, "运行数据🚀目录");
    auto previous = spdlog::default_logger();
    {
        const bool ok = maaweb::webui::init_logging(data_dir, maaweb::webui::LogLevel::Debug);
        REQUIRE(ok);
        spdlog::info("路径编码验证 {}", "中文标记");
        spdlog::default_logger()->flush();
        spdlog::set_default_logger(previous);
    }

    const auto main_log = util::read_file_bytes(data_dir / "logs" / "maaweb.log", 1u << 20u);
    REQUIRE(main_log.has_value());
    CHECK(main_log->find("中文标记") != std::string::npos);

    auto events = maaweb::webui::init_events_log(data_dir);
    REQUIRE(events != nullptr);
    events->info("{\"msg\":\"事件落盘\"}");
    spdlog::drop("events");
    events.reset();
    const auto events_log = util::read_file_bytes(data_dir / "debug" / "events.log", 1u << 20u);
    REQUIRE(events_log.has_value());
    CHECK(events_log->find("事件落盘") != std::string::npos);
}
