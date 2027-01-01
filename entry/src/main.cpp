#include <CLI/CLI.hpp>

#include "daemon_process.h"
#include "tray_worker.h"
#include "crash/crash_handler.h"
#include "desktop/shell.h"
#include "main/daemon.h"
#include "main/options.h"
#include "main/paths.h"
#include "main/shell_target.h"
#include "util/console_encoding.h"
#include "util/path_encoding.h"

#include <charconv>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <vector>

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

// --listen 语法：host:port；纯数字 = 端口（host 默认 127.0.0.1）；纯 host = 端口默认 9527。
// 按最后一个冒号拆分，不支持省略端口的 IPv6 字面量。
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

// 经 CLI11 校验路径统一报错与退出码（解析错误走 CLI11 惯例，不占 0/1）
CLI::Validator make_listen_format_validator()
{
    return CLI::Validator {
        [](const std::string& value) { return parse_listen(value) ? std::string { } : std::string { "格式应为 host:port / 端口号 / host" }; },
        "LISTEN"
    };
}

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

void print_error(const std::string& message)
{
    std::fprintf(stderr, "MaaWeb: %s\n", message.c_str());
}

// 仅对本次 shell 自启的 daemon 做退出联动（预存 daemon / 浏览器 daemon 不动）。
struct OwnedDaemon {
    bool owned = false;
    maaweb::entry::SpawnedProcess process;
    maaweb::webui::ShellTarget target;

    void identify(const maaweb::webui::DaemonProbeResult& probe)
    {
        owned = probe.matches_child(process.pid);
        if (!owned)
            maaweb::entry::release_process(process);
    }

    ~OwnedDaemon() { shutdown(); }

    void shutdown()
    {
        if (!owned)
            return;
        owned = false;
        int exit_code = 0;
        if (!process.valid() || maaweb::entry::process_has_exited(process, exit_code))
            return;
        std::string error;
        if (!maaweb::webui::request_daemon_shutdown(target, 2000, &error, process.pid)) {
            std::fprintf(stderr, "MaaWeb: 通知 daemon 优雅停机失败: %s\n", error.c_str());
        }
        if (!maaweb::entry::wait_for_process(process, 5000, exit_code)) {
            std::fprintf(stderr, "MaaWeb: 等待 daemon 退出超时，daemon 可能仍在运行\n");
            maaweb::entry::release_process(process);
        }
    }
};

int run_gui_mode(const maaweb::webui::DaemonOptions& options,
    const std::vector<std::string>& daemon_args)
{
    namespace webui = maaweb::webui;
    namespace entry = maaweb::entry;

    const std::filesystem::path exe = webui::executable_path();
    if (exe.empty()) {
        print_error("无法定位可执行文件路径，退出");
        return 1;
    }
    const std::string daemon_log = maaweb::webui::util::path_to_utf8(exe.parent_path() / "logs" / "maaweb.log");
    {
        std::error_code ec;
        std::filesystem::create_directories(exe.parent_path() / "logs", ec);
        const auto crash_log = exe.parent_path() / "logs" / "maaweb.log";
        (void)maaweb::crash::install_handler(crash_log.native().c_str());
    }

    const webui::ShellTarget target = webui::resolve_shell_target(options);
    if (!target.ok) {
        print_error(target.error);
        return 1;
    }

    OwnedDaemon daemon;
    daemon.target = target;

    const webui::DaemonProbeResult probe = webui::probe_daemon(target);
    if (probe.kind == webui::DaemonProbeKind::Running
        || probe.kind == webui::DaemonProbeKind::Starting) {
        // 已有 daemon：直接开窗（多开去重），退出不停止它。
        if (probe.kind == webui::DaemonProbeKind::Starting) {
            std::fprintf(stderr, "MaaWeb: %s（core 装载完成后页面自动重连）\n", probe.detail.c_str());
        }
    } else if (probe.kind == webui::DaemonProbeKind::Absent) {
        std::string spawn_error;
        auto spawned = entry::spawn_daemon(exe, daemon_args, spawn_error);
        if (!spawned) {
            print_error("启动后台 daemon 失败: " + spawn_error);
            return 1;
        }
        daemon.process = *spawned;

        // 等端口就绪：轮询 /api/status，同时监测子进程提前退出。
        constexpr int kReadyTimeoutMs = 15000;
        constexpr int kPollIntervalMs = 100;
        const auto deadline = std::chrono::steady_clock::now()
            + std::chrono::milliseconds(kReadyTimeoutMs);
        bool ready = false;
        for (;;) {
            int exit_code = 0;
            if (entry::process_has_exited(daemon.process, exit_code)) {
                // 多开竞态：另一个壳抢先拉起了 daemon → 收敛到已有 daemon。
                const webui::DaemonProbeResult again = webui::probe_daemon(target);
                if (again.kind == webui::DaemonProbeKind::Running
                    || again.kind == webui::DaemonProbeKind::Starting) {
                    ready = true;
                    break;
                }
                print_error("daemon 子进程提前退出（code " + std::to_string(exit_code)
                    + "），详见日志 " + daemon_log);
                return 1;
            }

            const webui::DaemonProbeResult now = webui::probe_daemon(target);
            if (now.kind == webui::DaemonProbeKind::Running) {
                daemon.identify(now);
                ready = true;
                break;
            }
            if (now.kind == webui::DaemonProbeKind::Unauthorized
                || now.kind == webui::DaemonProbeKind::Foreign) {
                print_error(now.detail);
                // 子进程大概率因 bind 失败即将退出；短等一下回收，否则释放句柄。
                int code = 0;
                if (entry::wait_for_process(daemon.process, 1500, code)) {
                    // 已回收
                } else {
                    entry::release_process(daemon.process);
                }
                return 1;
            }
            if (std::chrono::steady_clock::now() >= deadline)
                break;
            std::this_thread::sleep_for(std::chrono::milliseconds(kPollIntervalMs));
        }

        if (!ready) {
            // 超时兜底再探一次：若期间有其它 daemon 就绪则接管，否则报错并收尾自启进程。
            const webui::DaemonProbeResult again = webui::probe_daemon(target);
            if (again.kind == webui::DaemonProbeKind::Running
                || again.kind == webui::DaemonProbeKind::Starting) {
                ready = true;
                daemon.identify(again);
            }
        }
        if (!ready) {
            print_error("等待 daemon 就绪超时（15s），详见日志 " + daemon_log);
            // 未确认 PID，不能向端口上的未知服务发送停机请求。
            int code = 0;
            if (!entry::wait_for_process(daemon.process, 3000, code)) {
                print_error("daemon 启动失败后未在 3s 内退出，继续后台运行（pid="
                    + std::to_string(daemon.process.pid) + "）");
                entry::release_process(daemon.process);
            }
            return 1;
        }
    } else {
        print_error(probe.detail);
        return 1;
    }

    maaweb::desktop::ShellOptions shell;
    shell.url = target.window_url;
    entry::TrayWorker worker(target);
    shell.close_to_tray = target.close_to_tray;
    shell.tray_state = [&worker] { return worker.state(); };
    shell.control = [&worker](bool start) { worker.submit(start); };
    const int shell_code = maaweb::desktop::run_shell(shell);
    // OwnedDaemon 析构：仅本次自启的 daemon 发送 /api/shutdown 并等待退出。
    return shell_code;
}

// Windows 走 wmain 直接读宽 argv，避免窄 argv 经 CP_ACP 丢失非 ACP 字符；
// CLI11 的宽 argv 重载内部按 UTF-8 转码，下面所有窄参数统一按 UTF-8 处理。
template <typename CharT>
int run_entry(int argc, CharT* argv[])
{
    CLI::App app { "MaaWeb - MAA（明日方舟小助手）的 C++ + Web 跨平台前端" };

    bool no_gui = false;
    app.add_flag("--no-gui", no_gui, "作为 daemon 运行（不装配 desktop 壳）");

    std::string listen;
    app.add_option("--listen", listen, "监听地址: host:port（纯数字视为端口，缺省 host=127.0.0.1、端口=9527）")
        ->check(make_listen_format_validator());

    std::string core_dir;
    app.add_option("--core-dir", core_dir, "MaaCore 与 resource/ 所在目录（指定后只探测此目录）");

    bool skip_core = false;
    app.add_flag("--skip-core", skip_core, "跳过 MaaCore 装载，使用 Stub");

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
        options.core_dir = maaweb::webui::util::utf8_to_path(core_dir);
    options.skip_core = skip_core;
    options.log_level = parse_log_level(log_level);
    if (!token.empty())
        options.token = token;
    if (!config_path.empty())
        options.config_path = maaweb::webui::util::utf8_to_path(config_path);

    // --no-gui 始终优先：本进程直接装配 webui 库作 daemon。
    if (no_gui) {
        return maaweb::webui::run_daemon(options);
    }

    // 默认 GUI 模式（D3）：后台 spawn 自身 --no-gui + 探测去重 + 装配 desktop 开窗。
    std::vector<std::string> daemon_args { "--no-gui" };
    if (!listen.empty()) {
        daemon_args.push_back("--listen");
        daemon_args.push_back(listen);
    }
    if (!core_dir.empty()) {
        daemon_args.push_back("--core-dir");
        daemon_args.push_back(core_dir);
    }
    if (skip_core)
        daemon_args.push_back("--skip-core");
    if (!token.empty()) {
        daemon_args.push_back("--token");
        daemon_args.push_back(token);
    }
    if (!config_path.empty()) {
        daemon_args.push_back("--config");
        daemon_args.push_back(config_path);
    }
    daemon_args.push_back("--log-level");
    daemon_args.push_back(log_level);

    return run_gui_mode(options, daemon_args);
}

} // namespace

#if defined(_WIN32)
int wmain(int argc, wchar_t* argv[])
#else
int main(int argc, char* argv[])
#endif
{
    maaweb::webui::util::ConsoleUtf8Scope console_utf8;
    return run_entry(argc, argv);
}
