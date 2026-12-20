#include "main/daemon.h"

#include "bus/event_bus.h"
#include "http/http_server.h"

#include "main/heartbeat.h"
#include "main/logging.h"
#include "main/signals.h"
#include "main/version.h"

#include <spdlog/spdlog.h>

#include <cstdio>
#include <filesystem>
#include <vector>

#if defined(_WIN32)
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace maaweb::webui {

namespace {

    // Q6：数据根目录 = 可执行文件同目录（core 装载约定同款；daemon 将来被壳后台
    // spawn 时 cwd 不可控，不能依赖工作目录）。失败返回空路径。
    std::filesystem::path exe_path()
    {
#if defined(_WIN32)
        wchar_t buffer[MAX_PATH] = { };
        const DWORD length = ::GetModuleFileNameW(nullptr, buffer, MAX_PATH);
        if (length == 0 || length >= MAX_PATH)
            return { };
        return std::filesystem::path { std::wstring_view { buffer, length } };
#else
        std::string buffer(4096, '\0');
        const auto length = ::readlink("/proc/self/exe", buffer.data(), buffer.size() - 1);
        if (length <= 0)
            return { };
        buffer.resize(static_cast<std::size_t>(length));
        return std::filesystem::path { buffer };
#endif
    }

} // namespace

int run_daemon(const DaemonOptions& options)
{
    const std::filesystem::path data_dir = exe_path().parent_path();
    if (data_dir.empty()) {
        std::fputs("MaaWeb: 无法定位可执行文件路径，退出\n", stderr);
        return 1;
    }

    if (!init_logging(data_dir, options.log_level)) {
        return 1; // init_logging 已向 stderr 输出结构化原因（Q13：启动失败）
    }

    // ---- 启动日志四要素：版本 / 生效 listen / 数据根目录 / core 状态 ----
    // Q4 三层优先级：显式 CLI > 配置文件 > 内置默认；M1 配置层暂缺，此处理解为两层。
    const ListenSpec listen = options.listen.value_or(kDefaultListen);
    spdlog::info("MaaWeb daemon v{} 启动", kWebUiVersion);
    spdlog::info("生效监听地址: {}:{} （来源: {}）", listen.host, listen.port,
        options.listen.has_value() ? "命令行" : "内置默认");
    spdlog::info("数据根目录: {}", data_dir.string());

    if (options.skip_core) {
        spdlog::info("core 装载: --skip-core 已指定（MaaCoreAdapter 于 M2 落地）");
    } else {
        spdlog::info("core 装载: MaaCoreAdapter 于 M2 落地");
    }
    // Q5：M1 仅解析存入；验收要求提示行只在 debug 级别出现
    if (options.core_dir) {
        spdlog::debug("core-dir=\"{}\": core 装载条目（M2）落地后生效", *options.core_dir);
    }
    if (options.skip_core) {
        spdlog::debug("--skip-core: core 装载条目（M2）落地后生效");
    }

    ShutdownSignal shutdown;
    if (!install_shutdown_handler(shutdown)) {
        spdlog::error("停机信号处理器注册失败");
        spdlog::shutdown();
        return 1;
    }

    // ---- [M1 · cpp-httplib 装配]（Q8a：daemon 直接装配，不设独立 app 层）----

    // Q13a：非回环监听强制 token；未提供即拒绝启动——
    // 否则形成"远程全 401 + 本地无人"的死锁态，用户无法自救
    const bool loopback_listen = listen.host == "127.0.0.1" || listen.host == "::1"
        || listen.host == "localhost";
    if (!loopback_listen && options.token.empty()) {
        spdlog::error("监听地址 {} 非回环，要求访问 token：请以 --token <token> 提供"
                      "（配置条目落地后亦可写入 maaweb.json）",
            listen.host);
        spdlog::default_logger()->flush();
        spdlog::shutdown();
        return 1;
    }

    // 静态目录搜索序（Q3b/Q14a）：exe 同目录优先，开发回落源码树
    std::vector<std::filesystem::path> static_dirs;
    static_dirs.push_back(data_dir / "front" / "dist");
#if defined(MAAWEB_SOURCE_DIR)
    static_dirs.push_back(std::filesystem::path { MAAWEB_SOURCE_DIR } / "front" / "dist");
#endif

    http::HttpServerConfig http_config;
    http_config.listen = listen;
    http_config.token = options.token;
    http_config.static_dirs = std::move(static_dirs);
    http::HttpServer http_server { std::move(http_config) };
    if (!http_server.start()) {
        spdlog::default_logger()->flush();
        spdlog::shutdown();
        return 1;
    }

    // ---- [M1 · 事件总线装配]（001 事件流；Q7a 固定扇出直连两落点）----
    // events_log 可空（目录创建失败降级为仅广播，不拒启）
    bus::EventBus event_bus { http_server, init_events_log(data_dir) };
    event_bus.start();

    // Q8b：心跳生产者是独立组件（与 M2 真回调生产者同形态），daemon 持有线程。
    // Q3a：永久保留，1s 一发，兼作 WS 应用层存活探测。
    std::jthread heartbeat = start_heartbeat_producer(event_bus);
    spdlog::info("事件总线就绪：心跳间隔 1s，事件落盘 debug/events.log");

    // ---- 停机顺序骨架（Q12）：对外服务 -> 内部组件 -> 日志 ----
    spdlog::info("daemon 就绪，等待停机请求");
    shutdown.wait();
    spdlog::info("收到停机请求，开始优雅停机");

    // [插槽 1] http stop：先礼貌关闭 WS，再打断 accept（Q7a）
    http_server.stop();

    // [插槽 2] bus drain（Q5a）：先停生产者（心跳），再让 bus 有界排空残余
    // （≤200ms，写盘留痕；广播侧 http 已停，落空无害——状态类当前值由客户端
    // 重连后 REST 快照补发，见 001）
    heartbeat.request_stop();
    heartbeat.join();
    event_bus.request_stop_and_drain();
    spdlog::info("事件总线已停止");

    spdlog::info("MaaWeb daemon 已停止");
    spdlog::default_logger()->flush();
    spdlog::shutdown();
    return 0;
}

} // namespace maaweb::webui
