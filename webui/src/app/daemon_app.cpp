#include "app/daemon_app.h"

#include "app/daemon_boot.h"
#include "app/daemon_context.h"
#include "bus/event_bus.h"
#include "bus/event_normalizer.h"
#include "config/config_store.h"
#include "core/core_native.h"
#include "core/core_stub.h"
#include "http/http_api.h"
#include "http/http_server.h"
#include "main/heartbeat.h"
#include "main/logging.h"
#include "net/http_queue.h"
#include "recognition/recognition_store.h"
#include "resources/activity_source.h"
#include "resources/infrast_plan_store.h"
#include "resources/item_catalog.h"
#include "resources/operator_catalog.h"
#include "resources/recruit_tag_catalog.h"
#include "resources/stage_catalog.h"
#include "tasks/record_writer.h"
#include "tasks/report_handler.h"
#include "tasks/start_coordinator.h"
#include "tasks/task_run_tracker.h"

#include <spdlog/spdlog.h>

#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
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

    // 生命周期状态机串行化：保护 start/stop/connect/put_tasks/status 的
    // "检查 → 动作"原子性，避免并发 Start / Start·Stop / Connect·Start 的 TOCTOU。
    // 仅 app 组合根持有；core 回调线程只 publish_raw，不触碰此锁（无锁链反转）。
    std::mutex runtime_mutex;

    // 声明序 = 逆析构序的安全约束：heartbeat / core_adapter 依赖 event_bus，
    // event_bus 广播 sink 捕获 http_server，故逆序析构为
    // heartbeat → core_adapter → http_queue → event_bus → http_server → config_store。
    // stop() 先 join 队列与总线，再释放两者回调共同依赖的 report_handler。
    std::unique_ptr<config::ConfigStore> config_store;
    net::CurlHttpClient http_client;
    // 声明在 http_server 之前：逆序析构保证 http_server 先于词典销毁（stop() 亦先停 http）。
    // activity_source 先于 stage_catalog 声明，析构时 stage_catalog 先释放、不再访问 activity_source。
    std::unique_ptr<resources::RecruitTagCatalog> recruit_tag_catalog;
    std::unique_ptr<resources::OperatorCatalog> operator_catalog;
    std::unique_ptr<resources::ItemCatalog> item_catalog;
    std::unique_ptr<resources::StageActivitySource> activity_source;
    std::unique_ptr<resources::StageCatalog> stage_catalog;
    // 声明在 http_server 与 start_coordinator 之前：两者都只捕获本指针/引用，
    // 逆序析构保证它们先释放。
    std::unique_ptr<resources::InfrastPlanStore> infrast_plan_store;
    std::unique_ptr<http::HttpServer> http_server;
    std::unique_ptr<tasks::TaskRunTracker> task_tracker;
    std::unique_ptr<tasks::RecordWriter> record_writer;
    std::unique_ptr<tasks::StartCoordinator> start_coordinator;
    std::unique_ptr<bus::EventBus> event_bus;
    std::unique_ptr<tasks::ReportHandler> report_handler;
    std::unique_ptr<net::HttpQueue> http_queue;
    std::unique_ptr<recognition::RecognitionStore> recognition_store;
    std::unique_ptr<core::MaaCoreAdapter> core_adapter;
    std::jthread heartbeat;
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

        // 非回环监听强制 token。三层合并后正常流程恒非空
        // （首次启动自动生成），此处为防御性兜底（http 层另有同款拦截）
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

        // 只读资源数据目录：core 探测命中（含 --skip-core）即可用；
        // 与 core 进程内实际加载哪份资源解耦，不触发任何 core 资源重载。
        const std::filesystem::path resource_dir = core_probe.found
            ? (core_probe.dir / "resource")
            : std::filesystem::path { };
        const auto client_type = [store = config_store.get()] {
            return config::doc_client_type(store->document());
        };
        const bool curl_available = net::CurlHttpClient::available();
        resources::ActivitySourceOptions activity_options;
        activity_options.cache_dir = data_dir / "cache" / "gui";
        activity_source = std::make_unique<resources::StageActivitySource>(
            curl_available ? static_cast<net::HttpTransport*>(&http_client) : nullptr,
            std::move(activity_options));
        activity_source->start();
        if (!curl_available) {
            spdlog::warn("libcurl 初始化失败，StageActivityV2 仅使用本地缓存，禁用联网刷新");
        }

        recruit_tag_catalog = std::make_unique<resources::RecruitTagCatalog>(resource_dir, client_type);
        operator_catalog = std::make_unique<resources::OperatorCatalog>(resource_dir, client_type);
        item_catalog = std::make_unique<resources::ItemCatalog>(resource_dir, client_type);
        stage_catalog = std::make_unique<resources::StageCatalog>(
            resource_dir, client_type, std::function<std::int64_t()> { }, activity_source.get());
        infrast_plan_store = std::make_unique<resources::InfrastPlanStore>(resource_dir, data_dir);
        // 任务侧通过解析器取得受控路径与同一份方案的时段快照。
        const tasks::InfrastPlanResolver infrast_resolver
            = [store = infrast_plan_store.get()](std::string_view filename, std::string& code)
            -> std::optional<tasks::InfrastPlanTarget> {
            if (store == nullptr) {
                code = "infrast_plan_not_found";
                return std::nullopt;
            }
            auto resolved = store->resolve(filename);
            if (!resolved.ok()) {
                code = resolved.error;
                return std::nullopt;
            }
            return std::move(resolved.target);
        };

        // 运行跟踪与事件归一化（drain 线程更新 tracker；status 只读当前链）
        task_tracker = std::make_unique<tasks::TaskRunTracker>();
        record_writer = std::make_unique<tasks::RecordWriter>(*config_store, *task_tracker);
        start_coordinator = std::make_unique<tasks::StartCoordinator>(
            *config_store, core_adapter, *task_tracker, runtime_mutex, infrast_resolver);

        // 端点实现拆于 http_api_*：REST 解析/编排不进入生命周期组合根。
        const DaemonContext context {
            runtime_mutex,
            *config_store,
            core_adapter,
            *task_tracker,
            *start_coordinator,
            request_shutdown,
            *stage_catalog,
            data_dir,
            [this](const nlohmann::json& payload) { event_bus->publish("subtask", payload); },
            infrast_resolver,
            std::bind_front(&tasks::RecordWriter::flush, record_writer.get()),
        };
        http::bind_config_api(http_config, context, options);
        http::bind_tasks_api(http_config, context);
        http::bind_control_api(http_config, context);
        http::bind_copilot_api(http_config, context);
        http::bind_resources_api(http_config, *recruit_tag_catalog, *operator_catalog, *item_catalog,
            *stage_catalog, *infrast_plan_store);
        http::bind_recognition_api(http_config, context);

        http_server = std::make_unique<http::HttpServer>(std::move(http_config));
        if (!http_server->start()) {
            return fail();
        }

        // ---- 事件总线装配 ----
        // events_log 可空（目录创建失败降级为仅广播，不拒启）；
        // WS 广播以 sink 注入，总线不感知 http 模块。
        http::HttpServer* const http_ptr = http_server.get();
        event_bus = std::make_unique<bus::EventBus>(
            [http_ptr](const std::string& type, const nlohmann::json& payload) {
                http_ptr->broadcast_event(type, payload);
            },
            init_events_log(data_dir),
            bus::EventNormalizer {
                std::bind_front(&tasks::TaskRunTracker::observe, task_tracker.get()) });
        // 监听者在 bus.start() 前注册；网络和落盘由各自的后台线程完成。
        bus::EventBus* const bus_ptr = event_bus.get();
        event_bus->add_listener(std::bind_front(&tasks::RecordWriter::on_event, record_writer.get()));
        if (curl_available) {
            http_queue = std::make_unique<net::HttpQueue>(http_client);
            report_handler = std::make_unique<tasks::ReportHandler>(*config_store, *http_queue,
                [bus_ptr](const nlohmann::json& payload) { bus_ptr->publish("report_failed", payload); });
            event_bus->add_listener(std::bind_front(&tasks::ReportHandler::on_event, report_handler.get()));
        } else {
            spdlog::warn("libcurl 初始化失败，已禁用数据上报");
        }
        recognition_store = std::make_unique<recognition::RecognitionStore>(data_dir,
            [bus_ptr](const std::string& type, const nlohmann::json& payload) { bus_ptr->publish(type, payload); });
        event_bus->add_listener(std::bind_front(&recognition::RecognitionStore::on_event, recognition_store.get()));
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

        // ---- core 装配：优先 Native，按目录来源决定失败处理方式 ----
        // 回调只投递（规则 3）：on_message = publish_raw（拷贝 + 无锁入队，零解析零阻塞）。
        // Native 装载消费探测命中结果：lib_path/resource_root 来自
        // CoreDirProbe，user_dir = 数据根目录（debug/asst.log 与 events.log 同住
        // debug/，cache/ 落数据根目录）。装载需数秒（全量资源）——装载窗口内
        // core_adapter 未发布，/api/status 由空指针检查 503 兜底
        const core::CoreCallbacks core_callbacks {
            [bus_ptr](core::AsstMsgId msg, std::string_view details) {
                bus_ptr->publish_raw(msg, details);
            },
        };
        if (!options.skip_core && core_probe.found) {
            auto native = std::make_unique<core::CoreNative>(core_callbacks);
            const core::CoreLoadResult native_load = native->load(
                core::CorePaths { core_probe.lib_path, core_probe.dir, data_dir });
            if (native_load.ok) {
                {
                    std::lock_guard lock(runtime_mutex);
                    core_adapter = std::move(native);
                }
                spdlog::info("core 就绪: MaaCore v{}（模式: native，事件经总线归一化至 WS）",
                    core_adapter->version());
            } else if (core_dir_explicit) {
                // 显式来源拒启：--core-dir 指明路径仍装载失败，
                // 降级 Stub 会违背显式意图，结构化报错退出
                spdlog::error("Native core 装载失败（--core-dir 显式），拒绝启动: [{}] {}",
                    native_load.code, native_load.detail);
                return fail();
            } else {
                // 自动来源（env / exe 同目录探测命中）降级 Stub
                spdlog::warn("Native core 装载失败，自动降级 Stub（连接/任务行为均为回放假体）"
                             ": [{}] {}",
                    native_load.code, native_load.detail);
            }
        }
        if (!core_adapter) {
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
            }
            spdlog::info("core 就绪: 版本 {}（模式: stub，事件经总线归一化至 WS）", stub_version);
        }

        // 每秒发送一次心跳，供客户端探测 WS 存活状态。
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

        // 先礼貌关闭 WS，再打断 accept
        if (http_server) {
            http_server->stop();
        }
        // 入站请求已停止后停止活动刷新 worker，并中断在途 libcurl 请求。
        if (activity_source) {
            activity_source->stop();
        }
        // 自动连接 worker 先停（可能在等 runtime_mutex 或已挂起连接）：
        // 取消 pending 并 join，之后才允许 core adapter 析构。
        if (start_coordinator) {
            start_coordinator->stop();
        }

        // 先停心跳再销毁 core，确保排空总线前不再有新事件入队。
        if (heartbeat.joinable()) {
            heartbeat.request_stop();
            heartbeat.join();
        }
        if (core_adapter) {
            core_adapter->stop();
            core_adapter.reset();
        }

        // 保持总线可用直至所有结果回调退出；总线残余上报由已停止的队列拒收。
        if (http_queue)
            http_queue->stop();

        // 限时排空残余事件以写入日志。HTTP 已停止，客户端重连后通过 REST 获取状态。
        if (event_bus) {
            event_bus->request_stop_and_drain();
            report_handler.reset(); // 退出前完成已接收的 ID 回写
            recognition_store.reset();
            spdlog::info("事件总线已停止");
        }
        record_writer.reset(); // 总线已停止投递，完成剩余执行记录写回并 join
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
