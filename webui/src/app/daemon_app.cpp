#include "app/daemon_app.h"

#include "app/daemon_boot.h"
#include "app/daemon_context.h"
#include "bus/event_bus.h"
#include "bus/event_normalizer.h"
#include "config/config_store.h"
#include "core/core_native.h"
#include "core/core_stub.h"
#include "http/http_api.h"
#include "http/http_reply.h"
#include "http/http_server.h"
#include "main/heartbeat.h"
#include "main/logging.h"
#include "resources/recruit_tag_catalog.h"
#include "tasks/start_coordinator.h"
#include "tasks/task_run_tracker.h"

#include <spdlog/spdlog.h>

#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <utility>

namespace maaweb::webui::app {

struct DaemonApp::Impl {
    Impl(std::filesystem::path dir, const DaemonOptions& opts, std::function<void()> shutdown_cb)
        : data_dir(std::move(dir))
        , options(opts)
        , request_shutdown(std::move(shutdown_cb))
    {
    }

    std::filesystem::path data_dir;
    DaemonOptions options;
    std::function<void()> request_shutdown;

    // M3 生命周期状态机串行化：保护 start/stop/connect/put_tasks/status 的
    // "检查 → 动作"原子性，避免并发 Start / Start·Stop / Connect·Start 的 TOCTOU。
    // 仅 app 组合根持有；core 回调线程只 publish_raw，不触碰此锁（无锁链反转）。
    std::mutex runtime_mutex;

    // 声明序 = 逆析构序的安全约束：heartbeat / core_adapter 依赖 event_bus，
    // event_bus 广播 sink 捕获 http_server，故逆序析构为
    // heartbeat → core_adapter → event_bus → http_server → config_store。
    // 正常停机顺序由 stop() 显式固定。
    std::unique_ptr<config::ConfigStore> config_store;
    // 声明在 http_server 之前：逆序析构保证 http_server 先于词典销毁（stop() 亦先停 http）
    std::unique_ptr<resources::RecruitTagCatalog> recruit_tag_catalog;
    std::unique_ptr<http::HttpServer> http_server;
    std::unique_ptr<tasks::TaskRunTracker> task_tracker;
    std::unique_ptr<tasks::StartCoordinator> start_coordinator;
    std::unique_ptr<bus::EventNormalizer> event_normalizer;
    std::unique_ptr<bus::EventBus> event_bus;
    std::unique_ptr<core::MaaCoreAdapter> core_adapter;
    std::jthread heartbeat;
    std::string core_mode = "stub";
    bool stopped = false;

    ~Impl() { stop(); }

    bool start()
    {
        std::optional<ConfigBootstrap> bootstrap = load_config_bootstrap(data_dir, options);
        if (!bootstrap) {
            return fail();
        }
        config_store = std::move(bootstrap->store);
        const ListenSpec listen = bootstrap->listen;
        const std::string token = bootstrap->token;

        const std::optional<CoreProbeBootstrap> core_bootstrap
            = probe_core_bootstrap(options, data_dir);
        if (!core_bootstrap) {
            return fail();
        }
        const core::CoreDirProbe& core_probe = core_bootstrap->probe;
        const bool core_dir_explicit = core_bootstrap->explicit_dir;

        // Q13a：非回环监听强制 token。三层合并后正常流程恒非空
        // （Q3 首启无条件生成），此处为防御性兜底（http 层另有同款拦截）
        const bool loopback_listen = listen.host == "127.0.0.1" || listen.host == "::1"
            || listen.host == "localhost";
        if (!loopback_listen && token.empty()) {
            spdlog::error("监听地址 {} 非回环且 token 为空（防御性拦截，不应到达）："
                          "请以 --token <token> 提供或写入 maaweb.json 的 listen.token",
                listen.host);
            return fail();
        }

        http::HttpServerConfig http_config;
        if (!configure_static_assets(http_config, data_dir)) {
            return fail();
        }
        http_config.listen = listen;
        http_config.token = token;

        // 只读资源数据目录（014 同规则）：core 探测命中（含 --skip-core）即可用；
        // 与 core 进程内实际加载哪份资源解耦，不触发任何 core 资源重载。
        const std::filesystem::path resource_dir = core_probe.found
            ? (core_probe.dir / "resource")
            : std::filesystem::path { };
        recruit_tag_catalog = std::make_unique<resources::RecruitTagCatalog>(
            resource_dir, [store = config_store.get()] {
                return config::doc_client_type(store->document());
            });

        // M3：运行跟踪与事件归一化（drain 线程更新 tracker；status 只读当前链）
        task_tracker = std::make_unique<tasks::TaskRunTracker>();
        start_coordinator = std::make_unique<tasks::StartCoordinator>(
            *config_store, core_adapter, *task_tracker, runtime_mutex);
        event_normalizer = std::make_unique<bus::EventNormalizer>(*task_tracker);

        // 端点实现拆于 http_api_*：REST 解析/编排不进入生命周期组合根。
        const DaemonContext context {
            runtime_mutex,
            *config_store,
            core_adapter,
            *task_tracker,
            *start_coordinator,
            core_mode,
            request_shutdown,
        };
        http::bind_config_api(http_config, context, options);
        http::bind_tasks_api(http_config, context);
        http::bind_control_api(http_config, context);
        http_config.get_resource_recruit_tags = [catalog = recruit_tag_catalog.get()] {
            return http::json_reply(200, catalog->snapshot());
        };

        http_server = std::make_unique<http::HttpServer>(std::move(http_config));
        if (!http_server->start()) {
            return fail();
        }

        // ---- [M1 · 事件总线装配]（001 事件流；Q7a 固定扇出直连两落点）----
        // events_log 可空（目录创建失败降级为仅广播，不拒启）；
        // WS 广播以 sink 注入，总线不感知 http 模块。
        http::HttpServer* const http_ptr = http_server.get();
        bus::EventNormalizer* const normalizer_ptr = event_normalizer.get();
        event_bus = std::make_unique<bus::EventBus>(
            [http_ptr](const std::string& type, const nlohmann::json& payload) {
                http_ptr->broadcast_event(type, payload);
            },
            init_events_log(data_dir),
            [normalizer_ptr](const bus::RawEvent& raw) {
                return normalizer_ptr->normalize(raw);
            });
        // 自动连接→启动协调器：drain 线程只喂状态机（非阻塞），发布走总线无锁入队；
        // 监听者须在 bus.start() 前注册（001 事件流约定）。
        bus::EventBus* const bus_ptr = event_bus.get();
        tasks::StartCoordinator* const coordinator_ptr = start_coordinator.get();
        event_bus->add_listener(
            [coordinator_ptr](const std::string& type, const nlohmann::json& payload) {
                coordinator_ptr->on_event(type, payload);
            });
        start_coordinator->set_event_publisher(
            [bus_ptr](const std::string& type, const nlohmann::json& payload) {
                bus_ptr->publish(type, payload);
            });
        event_bus->start();

        // ---- [M2 · core 装配：Native 优先，失败按来源分派（D-a）]----
        // 回调只投递（规则 3）：on_message = publish_raw（拷贝 + 无锁入队，零解析零阻塞）。
        // Native 装载消费探测命中结果（002 条目②）：lib_path/resource_root 来自
        // CoreDirProbe，user_dir = 数据根目录（debug/asst.log 与 events.log 同住
        // debug/，cache/ 落数据根目录）。装载需数秒（全量资源）——装载窗口内
        // core_adapter 未发布，/api/status 由空指针检查 503 兜底
        const core::CoreCallbacks core_callbacks {
            [bus_ptr](core::AsstMsgId msg, std::string_view details) {
                bus_ptr->publish_raw(msg, details);
            },
        };
        bool core_ready = false;
        if (!options.skip_core && core_probe.found) {
            auto native = std::make_unique<core::CoreNative>(core_callbacks);
            const core::CoreLoadResult native_load = native->load(
                core::CorePaths { core_probe.lib_path, core_probe.dir, data_dir });
            if (native_load.ok) {
                {
                    std::lock_guard lock(runtime_mutex);
                    core_adapter = std::move(native);
                    core_mode = "native";
                }
                core_ready = true;
                spdlog::info("core 就绪: MaaCore v{}（模式: native，事件经总线归一化至 WS）",
                    core_adapter->version());
            } else if (core_dir_explicit) {
                // 显式来源拒启（D-a）：--core-dir 指明路径仍装载失败，
                // 降级 Stub 会违背显式意图，结构化报错退出
                spdlog::error("Native core 装载失败（--core-dir 显式），拒绝启动: [{}] {}",
                    native_load.code, native_load.detail);
                return fail();
            } else {
                // 自动来源（env / exe 同目录探测命中）降级 Stub（001 降级链）
                spdlog::warn("Native core 装载失败，自动降级 Stub（连接/任务行为均为回放假体）"
                             ": [{}] {}",
                    native_load.code, native_load.detail);
            }
        }
        if (!core_ready) {
            auto stub = std::make_unique<core::CoreStub>(
                core_callbacks, core::StubConfig { }); // 默认 150ms 步进：前端日志滚动有真实节奏
            const core::CoreLoadResult core_load
                = stub->load(core::CorePaths { { }, { }, data_dir });
            if (!core_load.ok) {
                // Stub 恒 ok：防御性兜底（Native 装载失败已在上文分派处理）
                spdlog::error("core 装载失败，拒绝启动: [{}] {}", core_load.code, core_load.detail);
                return fail();
            }
            const std::string stub_version = stub->version();
            {
                std::lock_guard lock(runtime_mutex);
                core_adapter = std::move(stub);
                core_mode = "stub";
            }
            core_ready = true;
            spdlog::info("core 就绪: 版本 {}（模式: stub，事件经总线归一化至 WS）", stub_version);
        }

        // Q8b：心跳生产者是独立组件（与 M2 真回调生产者同形态），组合根持有线程。
        // Q3a：永久保留，1s 一发，兼作 WS 应用层存活探测。
        heartbeat = start_heartbeat_producer(*event_bus);
        start_coordinator->start();
        spdlog::info("事件总线就绪：心跳间隔 1s，事件落盘 debug/events.log");
        return true;
    }

    void stop()
    {
        if (stopped) {
            return;
        }
        stopped = true;

        // ---- 停机顺序骨架（Q12）：对外服务 -> 内部组件 -> 总线 ----
        // [插槽 1] http stop：先礼貌关闭 WS，再打断 accept（Q7a）
        if (http_server) {
            http_server->stop();
        }
        // 自动连接 worker 先停（可能在等 runtime_mutex 或已挂起连接）：
        // 取消 pending 并 join，之后才允许 core adapter 析构。
        if (start_coordinator) {
            start_coordinator->stop();
        }

        // [插槽 2] 生产者停止：心跳 → core adapter。adapter 先 stop（运行中则触发
        // 回放停止）再析构 join 回放线程——此后无新事件入队（M2 修订）
        if (heartbeat.joinable()) {
            heartbeat.request_stop();
            heartbeat.join();
        }
        if (core_adapter) {
            core_adapter->stop();
            core_adapter.reset();
        }

        // [插槽 3] bus drain（Q5a）：生产者全停后残余有界排空
        // （≤200ms，写盘留痕；广播侧 http 已停，落空无害——状态类当前值由客户端
        // 重连后 REST 快照补发，见 001）
        if (event_bus) {
            event_bus->request_stop_and_drain();
            spdlog::info("事件总线已停止");
        }
        if (task_tracker) {
            task_tracker->reset();
        }
    }

    // 启动失败统一回收：已启动的组件立即停掉（保持日志仍可写，由 run_daemon 统一 flush）
    bool fail()
    {
        stop();
        return false;
    }
};

DaemonApp::DaemonApp(std::filesystem::path data_dir, const DaemonOptions& options,
    std::function<void()> request_shutdown)
    : impl_(std::make_unique<Impl>(std::move(data_dir), options, std::move(request_shutdown)))
{
}

DaemonApp::~DaemonApp() = default;

bool DaemonApp::start()
{
    return impl_->start();
}

void DaemonApp::stop()
{
    if (impl_) {
        impl_->stop();
    }
}

} // namespace maaweb::webui::app
