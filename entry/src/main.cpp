#include <CLI/CLI.hpp>

#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <set>
#include <string>

#include "desktop/shell.h"
#include "main/daemon.h"
#include "main/options.h"

namespace {

std::optional<int> parse_port(const std::string& text)
{
    int value = 0;
    const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
    if (result.ec != std::errc { } || result.ptr != text.data() + text.size())
        return std::nullopt;
    if (value < 0 || value > 65535)
        return std::nullopt;
    return value;
}

// --listen 语法（Q3）：host:port；纯数字 = 端口（host 默认 127.0.0.1）；纯 host = 端口默认 9527。
// IPv6 字面量（多冒号）暂不支持，M1 验收场景不涉及，远程访问需求落地时再议。
std::optional<maaweb::webui::ListenSpec> parse_listen(const std::string& text)
{
    using maaweb::webui::ListenSpec;

    if (text.empty())
        return std::nullopt;

    const auto colon = text.rfind(':');
    if (colon != std::string::npos) {
        if (colon == 0 || colon + 1 == text.size())
            return std::nullopt;
        const auto port = parse_port(text.substr(colon + 1));
        if (!port)
            return std::nullopt;
        return ListenSpec { text.substr(0, colon), *port };
    }
    if (const auto port = parse_port(text)) {
        return ListenSpec { "127.0.0.1", *port };
    }
    return ListenSpec { text, 9527 };
}

// 经 CLI11 校验路径统一报错与退出码（Q13：解析错误走 CLI11 惯例，不占 0/1）
const CLI::Validator kListenFormat {
    [](const std::string& value) { return parse_listen(value) ? std::string { } : std::string { "格式应为 host:port / 端口号 / host" }; },
    "LISTEN"
};

maaweb::webui::LogLevel parse_log_level(const std::string& text)
{
    if (text == "debug")
        return maaweb::webui::LogLevel::Debug;
    if (text == "warn")
        return maaweb::webui::LogLevel::Warn;
    if (text == "error")
        return maaweb::webui::LogLevel::Error;
    return maaweb::webui::LogLevel::Info;
}

} // namespace

int main(int argc, char* argv[])
{
    CLI::App app { "MaaWeb - MAA（明日方舟小助手）的 C++ + Web 跨平台前端" };

    // Q2：M1 阶段无参数 = --no-gui = 直接当 daemon；M4 壳装配落地后切换默认分支
    bool no_gui = false;
    app.add_flag("--no-gui", no_gui, "作为 daemon 运行（不装配 desktop 壳）");

    std::string listen;
    app.add_option("--listen", listen, "监听地址: host:port（纯数字视为端口，缺省 host=127.0.0.1、端口=9527）")
        ->check(kListenFormat);

    std::string core_dir;
    app.add_option("--core-dir", core_dir, "MaaCore 与 resource/ 所在目录（M2 生效）");

    bool skip_core = false;
    app.add_flag("--skip-core", skip_core, "跳过 MaaCore 装载（M2 生效）");

    std::string token;
    app.add_option("--token", token,
        "访问 token：三层优先级 CLI > maaweb.json > 首启自动生成；非回环监听时必须非空");

    std::string config_path;
    app.add_option("--config", config_path, "配置文件路径（默认: 可执行文件同目录 config/maaweb.json）");

    std::string log_level = "info";
    app.add_option("--log-level", log_level, "日志级别: debug|info|warn|error")
        ->capture_default_str()
        ->check(CLI::IsMember { std::set<std::string> { "debug", "info", "warn", "error" } });

    CLI11_PARSE(app, argc, argv); // 解析失败: 打印错误与用法、非零退出（CLI11 惯例）

    maaweb::webui::DaemonOptions options;
    if (!listen.empty())
        options.listen = parse_listen(listen);
    if (!core_dir.empty())
        options.core_dir = core_dir;
    options.skip_core = skip_core;
    options.log_level = parse_log_level(log_level);
    if (!token.empty())
        options.token = token;
    if (!config_path.empty())
        options.config_path = config_path;

    // 临时开发桥接：MAAWEB_DESKTOP_URL 非空时默认分支开窗（连手动启动的 --no-gui daemon）。
    // daemon 探测/spawn 落地后移除；--no-gui 始终优先。未设置时保持 M1 现状直接运行 daemon。
    if (!no_gui) {
        const char* desktop_url = std::getenv("MAAWEB_DESKTOP_URL");
        if (desktop_url != nullptr && desktop_url[0] != '\0') {
            maaweb::desktop::ShellOptions shell;
            shell.url = desktop_url;
            return maaweb::desktop::run_shell(shell);
        }
    }

    return maaweb::webui::run_daemon(options);
}
