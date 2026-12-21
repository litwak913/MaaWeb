#include "main/daemon.h"

#include "bus/event_bus.h"
#include "config/config_store.h"
#include "core/core_native.h"
#include "core/core_paths.h"
#include "core/core_stub.h"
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
#include <memory>
#include <optional>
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

    // ---- [M2 · core 装配探测]（001 core 装载约定；Native 轮 D-a）----
    // adapter 声明先于 http 装配：钩子闭包按引用捕获，装配完成前到达的请求
    // 由闭包内空指针检查 503 兜底（竞态窗口毫秒级，不应到达）。
    // core_mode 同理闭包捕获，装配槽内按实际结果置 "native" / "stub"
    std::unique_ptr<core::MaaCoreAdapter> core_adapter;
    std::string core_mode = "stub";
    // 候选链三层优先级（001）：--core-dir（CLI 显式）> MAA_CORE_DIR > exe 同目录。
    // 显式 --core-dir 独占候选链（CLI 显式即整体覆盖，与配置三层优先级同款），
    // 探测/装载失败一律拒启——显式意图不容静默回落（D-a）
    std::vector<std::filesystem::path> core_candidates;
    const bool core_dir_explicit = options.core_dir.has_value();
    if (core_dir_explicit) {
        core_candidates.emplace_back(*options.core_dir);
    } else {
        if (const char* env_dir = std::getenv("MAA_CORE_DIR");
            env_dir != nullptr && *env_dir != '\0') {
            core_candidates.emplace_back(env_dir);
        }
        core_candidates.push_back(data_dir);
    }
    const core::CoreDirProbe core_probe = core::probe_core_dir(core_candidates);
    if (options.skip_core) {
        spdlog::info("core 装载: --skip-core 已指定，使用 Stub（回放假体）");
    } else if (core_probe.found) {
        spdlog::info("core 目录命中: {}（动态库: {}），Native 装载于服务装配后进行",
            core_probe.dir.string(), core_probe.lib_path.string());
    } else if (core_dir_explicit) {
        spdlog::error("显式 --core-dir 探测失败，拒绝启动: {}", core_probe.detail);
        spdlog::default_logger()->flush();
        spdlog::shutdown();
        return 1;
    } else {
        spdlog::warn("未找到可用的 core 目录，自动降级 Stub: {}", core_probe.detail);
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
    // M2：status 钩子——core 状态如实上报（001 REST 草案 + core_mode 字段）。
    // core_mode 为装配槽写入的实际值（native / stub）；current_chain 留 null
    // （M3 任务状态机条目落地）
    http_config.get_status = [&core_adapter, &core_mode]() -> http::ConfigReply {
        if (!core_adapter) {
            return { 503, nlohmann::json { { "error", "core_not_ready" } }.dump() };
        }
        const nlohmann::json body = {
            { "webui_version", kWebUiVersion },
            { "core_mode", core_mode },
            { "core_version", core_adapter->version() },
            { "core_loaded", true },
            { "connected", core_adapter->connected() },
            { "running", core_adapter->running() },
            { "current_chain", nullptr },
        };
        return { 200, body.dump() };
    };
    // M2：connect 钩子——字段校验 + "先选项后连接"编排（001 接口节）。
    // 202 + call_id；结果经 WS async_call 帧（async_call_id 关联）回传
    http_config.connect = [&core_adapter](const std::string& body) -> http::ConfigReply {
        const auto error = [](int status, std::string_view code) {
            return http::ConfigReply { status, nlohmann::json { { "error", code } }.dump() };
        };
        if (!core_adapter) {
            return error(503, "core_not_ready");
        }
        const nlohmann::json parsed
            = nlohmann::json::parse(body, nullptr, /*allow_exceptions=*/false);
        if (parsed.is_discarded()) {
            return error(400, "invalid_json");
        }
        // 必填字段：非空字符串（client_type 为游戏客户端类型，表单必选）
        const auto string_field = [&](const char* key) -> std::optional<std::string> {
            const auto it = parsed.find(key);
            if (it == parsed.end() || !it->is_string() || it->get_ref<const std::string&>().empty()) {
                return std::nullopt;
            }
            return it->get<std::string>();
        };
        const auto adb_path = string_field("adb_path");
        const auto address = string_field("address");
        const auto client_type = string_field("client_type");
        if (!adb_path || !address || !client_type) {
            return error(400, "missing_field");
        }
        // 可选字段缺省（Q13/Q14：config 默认 General、touch_mode 默认 adb——均透传 core）
        std::string touch_mode = "adb";
        std::string connect_config = "General";
        if (const auto it = parsed.find("touch_mode"); it != parsed.end() && it->is_string()) {
            touch_mode = it->get<std::string>();
        }
        if (const auto it = parsed.find("config"); it != parsed.end() && it->is_string()) {
            connect_config = it->get<std::string>();
        }
        // running 中拒绝重连（重复 Start 由状态机拒绝——002 M3 验收同款语义）；
        // 已连接（idle）允许重复 connect = 重连语义
        if (core_adapter->running()) {
            return error(409, "task_running");
        }
        if (!core_adapter->set_instance_option(core::InstanceOptionKey::TouchMode, touch_mode)) {
            return error(400, "invalid_touch_mode");
        }
        core_adapter->set_instance_option(core::InstanceOptionKey::ClientType, *client_type);
        // 可选 extras（M2 Native 轮 D-c）：touch mode 对应 control-unit 的附加
        // 配置对象，透传 AsstSetConnectionExtras（name = touch_mode 取值）——
        // MaaFw（MaaLinuxControlUnit）与 MumuExtras 等依赖此通道。
        // 时序：实例选项后、连接前（001 接口节约定）
        if (const auto it = parsed.find("extras"); it != parsed.end()) {
            if (!it->is_object()
                || !core_adapter->set_connection_extras(touch_mode, *it)) {
                return error(400, "invalid_extras");
            }
        }
        const core::AsyncCallId call_id = core_adapter->async_connect(
            core::ConnectParams { *adb_path, *address, connect_config });
        if (call_id <= core::kInvalidAsyncCallId) {
            return error(502, "connect_submit_failed");
        }
        return { 202, nlohmann::json { { "call_id", call_id } }.dump() };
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

    // ---- [M2 · core 装配：Native 优先，失败按来源分派（D-a）]----
    // 回调只投递（规则 3）：on_message = publish_raw（拷贝 + 无锁入队，零解析零阻塞）。
    // Native 装载消费探测命中结果（002 条目②）：lib_path/resource_root 来自
    // CoreDirProbe，user_dir = 数据根目录（debug/asst.log 与 events.log 同住
    // debug/，cache/ 落数据根目录）。装载需数秒（全量资源）——装载窗口内
    // core_adapter 未发布，/api/status 由空指针检查 503 兜底
    const core::CoreCallbacks core_callbacks {
        [&event_bus](core::AsstMsgId msg, std::string_view details) {
            event_bus.publish_raw(msg, details);
        },
    };
    bool core_ready = false;
    if (!options.skip_core && core_probe.found) {
        auto native = std::make_unique<core::CoreNative>(core_callbacks);
        const core::CoreLoadResult native_load = native->load(
            core::CorePaths { core_probe.lib_path, core_probe.dir, data_dir });
        if (native_load.ok) {
            core_adapter = std::move(native);
            core_mode = "native";
            core_ready = true;
            spdlog::info("core 就绪: MaaCore v{}（模式: native，事件经总线归一化至 WS）",
                core_adapter->version());
        } else if (core_dir_explicit) {
            // 显式来源拒启（D-a）：--core-dir 指明路径仍装载失败，
            // 降级 Stub 会违背显式意图，结构化报错退出
            spdlog::error("Native core 装载失败（--core-dir 显式），拒绝启动: [{}] {}",
                native_load.code, native_load.detail);
            http_server.stop();
            event_bus.request_stop_and_drain();
            spdlog::default_logger()->flush();
            spdlog::shutdown();
            return 1;
        } else {
            // 自动来源（env / exe 同目录探测命中）降级 Stub（001 降级链）
            spdlog::warn("Native core 装载失败，自动降级 Stub（连接/任务行为均为回放假体）"
                         ": [{}] {}",
                native_load.code, native_load.detail);
        }
    }
    if (!core_ready) {
        core_adapter = std::make_unique<core::CoreStub>(
            core_callbacks, core::StubConfig { }); // 默认 150ms 步进：前端日志滚动有真实节奏
        const core::CoreLoadResult core_load = core_adapter->load(core::CorePaths { { }, { }, data_dir });
        if (!core_load.ok) {
            // Stub 恒 ok：防御性兜底（Native 装载失败已在上文分派处理）
            spdlog::error("core 装载失败，拒绝启动: [{}] {}", core_load.code, core_load.detail);
            http_server.stop();
            event_bus.request_stop_and_drain();
            spdlog::default_logger()->flush();
            spdlog::shutdown();
            return 1;
        }
        spdlog::info("core 就绪: 版本 {}（模式: stub，事件经总线归一化至 WS）", core_adapter->version());
    }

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

    // [插槽 2] 生产者停止：心跳 → core adapter。adapter 先 stop（运行中则触发
    // 回放停止）再析构 join 回放线程——此后无新事件入队（M2 修订）
    heartbeat.request_stop();
    heartbeat.join();
    if (core_adapter) {
        core_adapter->stop();
        core_adapter.reset();
    }

    // [插槽 3] bus drain（Q5a）：生产者全停后残余有界排空
    // （≤200ms，写盘留痕；广播侧 http 已停，落空无害——状态类当前值由客户端
    // 重连后 REST 快照补发，见 001）
    event_bus.request_stop_and_drain();
    spdlog::info("事件总线已停止");

    spdlog::info("MaaWeb daemon 已停止");
    spdlog::default_logger()->flush();
    spdlog::shutdown();
    return 0;
}

} // namespace maaweb::webui
