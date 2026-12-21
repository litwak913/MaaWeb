#include "main/daemon.h"

#include "bus/event_bus.h"
#include "config/config_store.h"
#include "http/embedded_front.h"
#include "http/http_server.h"

#include "main/heartbeat.h"
#include "main/logging.h"
#include "main/signals.h"
#include "main/version.h"

#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#include <cstdio>
#include <cstdlib>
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

    // ---- [M1 · 配置装载]（Q2c：exe 同目录默认，--config 覆盖）----
    // 拒启类失败（version 不识别 / 主备双坏）结构化报错退出（001 迁移策略：不做静默猜测）
    const std::filesystem::path config_file = options.config_path.value_or(data_dir / "config" / "maaweb.json");
    config::ConfigStore config_store { config_file };
    const auto config_init = config_store.load_and_init();
    if (!config_init.ok) {
        spdlog::error("配置装载失败，拒绝启动: {}", config_init.error);
        spdlog::default_logger()->flush();
        spdlog::shutdown();
        return 1;
    }

    // ---- Q4 三层优先级落地：显式 CLI > 配置文件 > 内置默认 ----
    const nlohmann::json config_doc = config_store.document();
    const ListenSpec listen = config::resolve_listen(options.listen, config_doc);
    const std::string token = config::resolve_token(options.token, config_doc);
    if (!options.listen && !config::doc_listen(config_doc)) {
        spdlog::warn("配置 listen 字段缺失或无效，回退内置默认 {}:{}",
            kDefaultListen.host, kDefaultListen.port);
    }

    // ---- 启动日志四要素：版本 / 生效 listen / 数据根目录 / core 状态 ----
    spdlog::info("MaaWeb daemon v{} 启动", kWebUiVersion);
    spdlog::info("生效监听地址: {}:{} （来源: {}）", listen.host, listen.port,
        options.listen.has_value()                       ? "命令行"
            : config::doc_listen(config_doc).has_value() ? "配置文件"
                                                         : "内置默认");
    spdlog::info("访问 token 来源: {}", options.token.empty() ? "配置文件" : "命令行");
    spdlog::info("数据根目录: {}", data_dir.string());
    spdlog::info("配置文件: {}", config_file.string());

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

    // Q13a：非回环监听强制 token。三层合并后正常流程恒非空
    // （Q3 首启无条件生成），此处为防御性兜底（http 层另有同款拦截）
    const bool loopback_listen = listen.host == "127.0.0.1" || listen.host == "::1"
        || listen.host == "localhost";
    if (!loopback_listen && token.empty()) {
        spdlog::error("监听地址 {} 非回环且 token 为空（防御性拦截，不应到达）："
                      "请以 --token <token> 提供或写入 maaweb.json 的 listen.token",
            listen.host);
        spdlog::default_logger()->flush();
        spdlog::shutdown();
        return 1;
    }

    // ---- 静态资源来源解析（D19）：MAAWEB_FRONT_DIR 逃生口 > 嵌入 > 目录搜索链 ----
    std::vector<std::filesystem::path> static_dirs;
    http::HttpServerConfig http_config;
    if (const char* front_override = std::getenv("MAAWEB_FRONT_DIR");
        front_override != nullptr && *front_override != '\0') {
        // 逃生口语义：指了就必须生效——目录不存在即拒启，不做静默回落
        std::error_code ec;
        const std::filesystem::path override_dir { front_override };
        if (!std::filesystem::is_directory(override_dir, ec)) {
            spdlog::error("MAAWEB_FRONT_DIR=\"{}\" 不是有效目录，拒绝启动", override_dir.string());
            spdlog::default_logger()->flush();
            spdlog::shutdown();
            return 1;
        }
        static_dirs.push_back(override_dir);
        spdlog::info("静态资源来源: MAAWEB_FRONT_DIR=\"{}\"（显式逃生口）", override_dir.string());
    } else if (http::embedded_available()) {
        http_config.static_source = http::StaticSource::Embedded;
        spdlog::info("静态资源来源: 嵌入资源（{} 个文件）", http::embedded_file_count());
    } else {
        // 目录搜索链（Q3b/Q14a）：exe 同目录优先，开发回落源码树
        static_dirs.push_back(data_dir / "front" / "dist");
#if defined(MAAWEB_SOURCE_DIR)
        static_dirs.push_back(std::filesystem::path { MAAWEB_SOURCE_DIR } / "front" / "dist");
#endif
        spdlog::info("静态资源来源: 目录搜索链（{} 处，未嵌入构建）", static_dirs.size());
    }

    http_config.listen = listen;
    http_config.token = token;
    http_config.static_dirs = std::move(static_dirs);
    // Q10a：config 端点钩子。闭包按引用捕获 store 与 options（生命周期 = 本函数
    // 作用域；http_server.stop() 在作用域结束前 join 全部 handler 线程，无悬挂）。
    http_config.get_config = [&config_store] {
        return config_store.document().dump();
    };
    http_config.put_config = [&config_store, &options](const std::string& body) -> http::ConfigReply {
        // 外层包装（"config" 键）：避免 restart 提示混入文档、经"GET→PUT 回传"
        // 被未知字段透传策略持久化（Q12/Q7 联动裁决）
        const nlohmann::json before = config_store.document();
        const nlohmann::json parsed = nlohmann::json::parse(body, nullptr, /*allow_exceptions=*/false);
        if (parsed.is_discarded()) {
            return { 400, nlohmann::json { { "error", "invalid_json" } }.dump() };
        }
        const config::ApplyResult applied = config_store.apply(parsed);
        if (!applied.ok) {
            return { applied.status, nlohmann::json { { "error", applied.error } }.dump() };
        }
        // Q15 两档语义：有效值变化 → restart_required；CLI 覆盖 → 不生效提示。
        // after = 落盘文档（apply 成功时即传入 body 本身）
        const config::RestartHint hint = config::restart_hint(options.listen, options.token, before, parsed);
        nlohmann::json response = {
            { "config", parsed },
            { "restart_required", hint.restart_required },
        };
        if (!hint.warning.empty()) {
            response["warning"] = hint.warning;
        }
        return { 200, response.dump() };
    };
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
