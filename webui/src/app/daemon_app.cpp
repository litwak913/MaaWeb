#include "app/daemon_app.h"

#include "bus/event_bus.h"
#include "bus/event_normalizer.h"
#include "config/config_store.h"
#include "core/core_native.h"
#include "core/core_paths.h"
#include "core/core_stub.h"
#include "http/embedded_front.h"
#include "http/http_server.h"
#include "main/heartbeat.h"
#include "main/logging.h"
#include "main/version.h"
#include "tasks/task_executor.h"
#include "tasks/task_queue.h"
#include "tasks/task_registry.h"
#include "tasks/task_run_tracker.h"

#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#include <cstdlib>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace maaweb::webui::app {

namespace {

    http::ConfigReply json_reply(int status, nlohmann::json body)
    {
        return { status, body.dump() };
    }

    // M3 统一错误体（Q10）：{"error":"<code>","params":{...}}，无参数时省略 params
    http::ConfigReply error_reply(int status, std::string_view code,
        nlohmann::json params = nlohmann::json::object())
    {
        nlohmann::json body { { "error", code } };
        if (params.is_object() && !params.empty()) {
            body["params"] = std::move(params);
        }
        return { status, body.dump() };
    }

    http::ConfigReply invalid_entry_reply(int status, std::size_t index,
        const std::string& field, const std::string& reason)
    {
        return error_reply(status, "invalid_task_entry",
            nlohmann::json {
                { "index", index },
                { "field", field },
                { "reason", reason },
            });
    }

} // namespace

struct DaemonApp::Impl {
    Impl(std::filesystem::path dir, const DaemonOptions& opts)
        : data_dir(std::move(dir))
        , options(opts)
    {
    }

    std::filesystem::path data_dir;
    DaemonOptions options;

    // M3 生命周期状态机串行化：保护 start/stop/connect/put_tasks/status 的
    // "检查 → 动作"原子性，避免并发 Start / Start·Stop / Connect·Start 的 TOCTOU。
    // 仅 app 组合根持有；core 回调线程只 publish_raw，不触碰此锁（无锁链反转）。
    std::mutex runtime_mutex;

    // 声明序 = 逆析构序的安全约束：heartbeat / core_adapter 依赖 event_bus，
    // event_bus 广播 sink 捕获 http_server，故逆序析构为
    // heartbeat → core_adapter → event_bus → http_server → config_store。
    // 正常停机顺序由 stop() 显式固定。
    std::unique_ptr<config::ConfigStore> config_store;
    std::unique_ptr<http::HttpServer> http_server;
    std::unique_ptr<tasks::TaskRunTracker> task_tracker;
    std::unique_ptr<bus::EventNormalizer> event_normalizer;
    std::unique_ptr<bus::EventBus> event_bus;
    std::unique_ptr<core::MaaCoreAdapter> core_adapter;
    std::jthread heartbeat;
    std::string core_mode = "stub";
    bool stopped = false;

    ~Impl() { stop(); }

    // 读取当前配置 task_queue 并规范化；损坏时给出 500 错误回复
    bool normalized_current_queue(nlohmann::json& out, http::ConfigReply& error) const
    {
        nlohmann::json queue = nlohmann::json::array();
        const nlohmann::json doc = config_store->document();
        if (const auto it = doc.find("task_queue"); it != doc.end() && !it->is_null()) {
            if (!it->is_array()) {
                spdlog::warn("当前配置 task_queue 不是数组，无法执行运行中操作");
                error = error_reply(500, "invalid_task_queue");
                return false;
            }
            queue = *it;
        }
        const tasks::QueueValidation validation = tasks::validate_task_queue(queue);
        if (!validation.ok) {
            spdlog::warn("当前配置任务队列无效: index={} field={} reason={}",
                validation.index, validation.field, validation.reason);
            error = invalid_entry_reply(500, validation.index, validation.field, validation.reason);
            return false;
        }
        out = validation.normalized;
        return true;
    }

    // 运行中改参下发：对已启用且仍活动（pending/running）的条目调用
    // core.set_task_params；disabled/已完成条目跳过（仅落盘，live=false）。
    // 调用方须持有 runtime_mutex 且已确认两份队列结构一致。
    std::optional<http::ConfigReply> apply_live_param_changes(
        const nlohmann::json& current_queue, const nlohmann::json& incoming_queue,
        std::vector<std::size_t>& live_indices)
    {
        live_indices.clear();
        if (!core_adapter || !core_adapter->running()) {
            return std::nullopt;
        }
        for (std::size_t index = 0; index < incoming_queue.size(); ++index) {
            const nlohmann::json& incoming = incoming_queue.at(index);
            const nlohmann::json& current = current_queue.at(index);
            const nlohmann::json params
                = incoming.contains("params") ? incoming.at("params") : nlohmann::json::object();
            const nlohmann::json current_params
                = current.contains("params") ? current.at("params") : nlohmann::json::object();
            if (params == current_params) {
                continue;
            }
            const auto enabled_it = incoming.find("enabled");
            const bool enabled = enabled_it == incoming.end() || !enabled_it->is_boolean()
                || enabled_it->get<bool>();
            if (!enabled) {
                continue;
            }
            const std::optional<std::int64_t> task_id
                = task_tracker ? task_tracker->active_task_id(index) : std::nullopt;
            if (!task_id) {
                continue; // 已完成/无 core 映射：仅保存配置，下次启动生效
            }
            if (!core_adapter->set_task_params(
                    static_cast<core::TaskId>(*task_id), params)) {
                spdlog::warn("任务参数热更新被 core 拒绝: index={} type={} task_id={}",
                    index, incoming.value("type", std::string { }), *task_id);
                return error_reply(409, "task_params_rejected",
                    nlohmann::json {
                        { "index", index },
                        { "type", incoming.value("type", std::string { }) },
                    });
            }
            spdlog::info("任务参数热更新已下发: index={} type={} task_id={}",
                index, incoming.value("type", std::string { }), *task_id);
            live_indices.push_back(index);
        }
        return std::nullopt;
    }

    bool start()
    {
        // ---- [M1 · 配置装载]（Q2c：exe 同目录默认，--config 覆盖）----
        // 拒启类失败（version 不识别 / 主备双坏）结构化报错退出
        // （001 迁移策略：不做静默猜测）
        const std::filesystem::path config_file
            = options.config_path.value_or(data_dir / "config" / "maaweb.json");
        config_store = std::make_unique<config::ConfigStore>(config_file);
        const auto config_init = config_store->load_and_init();
        if (!config_init.ok) {
            spdlog::error("配置装载失败，拒绝启动: {}", config_init.error);
            return fail();
        }

        // ---- Q4 三层优先级落地：显式 CLI > 配置文件 > 内置默认 ----
        const nlohmann::json config_doc = config_store->document();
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
        {
            std::string candidates_log;
            for (const auto& candidate : core_candidates) {
                if (!candidates_log.empty()) {
                    candidates_log += ", ";
                }
                candidates_log += candidate.string();
            }
            spdlog::debug("core 候选目录链: [{}]（来源: {}）", candidates_log,
                core_dir_explicit ? "--core-dir 显式" : "MAA_CORE_DIR / 可执行文件同目录");
        }
        const core::CoreDirProbe core_probe = core::probe_core_dir(core_candidates);
        if (options.skip_core) {
            spdlog::info("core 装载: --skip-core 已指定，使用 Stub（回放假体）");
        } else if (core_probe.found) {
            spdlog::info("core 目录命中: {}（动态库: {}），Native 装载于服务装配后进行",
                core_probe.dir.string(), core_probe.lib_path.string());
        } else if (core_dir_explicit) {
            spdlog::error("显式 --core-dir 探测失败，拒绝启动: {}", core_probe.detail);
            return fail();
        } else {
            spdlog::warn("未找到可用的 core 目录，自动降级 Stub: {}", core_probe.detail);
        }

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
                return fail();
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
        // Q10a：config 端点钩子。闭包捕获 this；http_server 在 Impl 生命周期内，
        // stop() 先 join 全部 handler 线程，无悬挂。
        http_config.get_config = [this] {
            return config_store->document().dump();
        };
        http_config.put_config = [this](const std::string& body) -> http::ConfigReply {
            std::lock_guard lock(runtime_mutex);
            // 外层包装（"config" 键）：避免 restart 提示混入文档、经"GET→PUT 回传"
            // 被未知字段透传策略持久化（Q12/Q7 联动裁决）
            const nlohmann::json before = config_store->document();
            const nlohmann::json parsed
                = nlohmann::json::parse(body, nullptr, /*allow_exceptions=*/false);
            if (parsed.is_discarded()) {
                spdlog::warn("PUT /api/config 请求体不是合法 JSON");
                return error_reply(400, "invalid_json");
            }
            // M3：PUT /api/config 联动校验 task_queue（缺席兼容，存在须为数组）
            nlohmann::json parsed_task_queue;
            bool task_queue_present = false;
            if (parsed.is_object()) {
                if (const auto task_queue = parsed.find("task_queue");
                    task_queue != parsed.end()) {
                    if (!task_queue->is_array()) {
                        spdlog::warn("PUT /api/config 的 task_queue 不是数组");
                        return error_reply(400, "invalid_task_queue");
                    }
                    const tasks::QueueValidation validation
                        = tasks::validate_task_queue(*task_queue);
                    if (!validation.ok) {
                        spdlog::warn("PUT /api/config 任务队列条目无效: index={} field={} reason={}",
                            validation.index, validation.field, validation.reason);
                        return invalid_entry_reply(400, validation.index, validation.field,
                            validation.reason);
                    }
                    parsed_task_queue = validation.normalized;
                    task_queue_present = true;
                }
            }
            // 运行中：task_queue 结构变化一律拒绝（与 WPF 相似）；仅 params 变化走热更新
            // （缺席 task_queue 等价空队列，结构变化同样拒绝）。
            std::vector<std::size_t> live_indices;
            if (parsed.is_object() && core_adapter && core_adapter->running()) {
                nlohmann::json current_queue;
                http::ConfigReply queue_error;
                if (!normalized_current_queue(current_queue, queue_error)) {
                    return queue_error;
                }
                const nlohmann::json incoming_queue
                    = task_queue_present ? parsed_task_queue : nlohmann::json::array();
                if (!tasks::same_queue_structure(current_queue, incoming_queue)) {
                    spdlog::warn("PUT /api/config 拒绝：运行中任务队列结构不可变");
                    return error_reply(409, "task_structure_locked");
                }
                if (const auto live_error = apply_live_param_changes(
                        current_queue, incoming_queue, live_indices)) {
                    return *live_error;
                }
            }
            const config::ApplyResult applied = config_store->apply(parsed);
            if (!applied.ok) {
                // M3 错误体 code 化：人读详情只进日志，wire 返回稳定 code + params
                spdlog::warn("配置写入失败: {}", applied.error);
                return error_reply(applied.status, applied.code, applied.params);
            }
            // Q15 两档语义：有效值变化 → restart_required；CLI 覆盖 → 不生效提示。
            // after = 落盘文档（apply 成功时即传入 body 本身）
            const config::RestartHint hint
                = config::restart_hint(options.listen, options.token, before, parsed);
            nlohmann::json response = {
                { "config", parsed },
                { "restart_required", hint.restart_required },
                { "live_indices", live_indices },
            };
            if (!hint.warning.empty()) {
                response["warning"] = hint.warning;
            }
            spdlog::info("配置已保存: restart_required={} live_params={}",
                hint.restart_required, live_indices.size());
            return { 200, response.dump() };
        };

        // M3：tasks 端点（001 REST 表 + Q8/Q9 契约）
        http_config.get_task_types = []() -> http::ConfigReply {
            return json_reply(200, tasks::describe_task_types());
        };
        http_config.get_tasks = [this]() -> http::ConfigReply {
            const nlohmann::json doc = config_store->document();
            nlohmann::json queue = nlohmann::json::array();
            if (const auto it = doc.find("task_queue");
                it != doc.end() && !it->is_null()) {
                if (!it->is_array()) {
                    return error_reply(500, "invalid_task_queue");
                }
                queue = *it;
            }
            const tasks::QueueValidation validation = tasks::validate_task_queue(queue);
            if (!validation.ok) {
                return invalid_entry_reply(500, validation.index, validation.field,
                    validation.reason);
            }
            return json_reply(200, nlohmann::json { { "queue", validation.normalized } });
        };
        http_config.put_tasks = [this](const std::string& body) -> http::ConfigReply {
            std::lock_guard lock(runtime_mutex);
            const nlohmann::json parsed
                = nlohmann::json::parse(body, nullptr, /*allow_exceptions=*/false);
            if (parsed.is_discarded()) {
                spdlog::warn("PUT /api/tasks 请求体不是合法 JSON");
                return error_reply(400, "invalid_json");
            }
            if (!parsed.is_object()) {
                spdlog::warn("PUT /api/tasks 请求体不是 object");
                return error_reply(400, "invalid_task_queue");
            }
            const auto queue_it = parsed.find("queue");
            if (queue_it == parsed.end() || !queue_it->is_array()) {
                spdlog::warn("PUT /api/tasks 缺少 queue 数组");
                return error_reply(400, "invalid_task_queue");
            }
            const tasks::QueueValidation validation = tasks::validate_task_queue(*queue_it);
            if (!validation.ok) {
                spdlog::warn("PUT /api/tasks 队列条目无效: index={} field={} reason={}",
                    validation.index, validation.field, validation.reason);
                return invalid_entry_reply(400, validation.index, validation.field,
                    validation.reason);
            }
            std::vector<std::size_t> live_indices;
            if (core_adapter && core_adapter->running()) {
                nlohmann::json current_queue;
                http::ConfigReply queue_error;
                if (!normalized_current_queue(current_queue, queue_error)) {
                    return queue_error;
                }
                if (!tasks::same_queue_structure(current_queue, validation.normalized)) {
                    spdlog::warn("PUT /api/tasks 拒绝：运行中任务队列结构不可变");
                    return error_reply(409, "task_structure_locked");
                }
                if (const auto live_error = apply_live_param_changes(
                        current_queue, validation.normalized, live_indices)) {
                    return *live_error;
                }
            }
            const config::ApplyResult applied
                = config_store->apply_task_queue(validation.normalized);
            if (!applied.ok) {
                spdlog::warn("任务队列写入失败: {}", applied.error);
                return error_reply(applied.status, applied.code, applied.params);
            }
            spdlog::info("任务队列已保存: {} 条，热更新 {} 条", validation.normalized.size(),
                live_indices.size());
            return json_reply(200,
                nlohmann::json {
                    { "queue", validation.normalized },
                    { "live_indices", live_indices },
                });
        };
        // 运行中单条目改参（PUT /api/tasks/{index}/params）：整份替换 params；
        // 活动条目必须 core 受理（false → 409 且不落盘）；disabled/已完成仅落盘
        // （live=false，下次启动生效）。
        http_config.put_task_params
            = [this](std::size_t index, const std::string& body) -> http::ConfigReply {
            std::lock_guard lock(runtime_mutex);
            const nlohmann::json parsed
                = nlohmann::json::parse(body, nullptr, /*allow_exceptions=*/false);
            if (parsed.is_discarded()) {
                spdlog::warn("PUT /api/tasks/{}/params 请求体不是合法 JSON", index);
                return error_reply(400, "invalid_json");
            }
            if (!parsed.is_object()) {
                spdlog::warn("PUT /api/tasks/{}/params 请求体不是 object", index);
                return error_reply(400, "invalid_task_params");
            }
            const auto params_it = parsed.find("params");
            if (params_it == parsed.end() || !params_it->is_object()) {
                spdlog::warn("PUT /api/tasks/{}/params 缺少 params 对象", index);
                return error_reply(400, "invalid_task_params");
            }
            nlohmann::json current_queue;
            http::ConfigReply queue_error;
            if (!normalized_current_queue(current_queue, queue_error)) {
                return queue_error;
            }
            if (index >= current_queue.size()) {
                spdlog::warn("PUT /api/tasks/{}/params 任务不存在（当前 {} 条）", index,
                    current_queue.size());
                return error_reply(404, "task_not_found", nlohmann::json { { "index", index } });
            }
            nlohmann::json entry = current_queue.at(index);
            entry["params"] = *params_it;
            const tasks::EntryValidation validation = tasks::validate_task_entry(entry);
            if (!validation.ok) {
                spdlog::warn("PUT /api/tasks/{}/params 参数无效: field={} reason={}", index,
                    validation.field, validation.reason);
                return invalid_entry_reply(400, index, validation.field, validation.reason);
            }
            bool live = false;
            if (core_adapter && core_adapter->running()
                && validation.normalized.at("enabled").get<bool>()) {
                const std::optional<std::int64_t> task_id
                    = task_tracker ? task_tracker->active_task_id(index) : std::nullopt;
                if (task_id) {
                    if (!core_adapter->set_task_params(static_cast<core::TaskId>(*task_id),
                            validation.normalized.at("params"))) {
                        spdlog::warn("单条目参数热更新被 core 拒绝: index={} type={} task_id={}",
                            index, validation.normalized.at("type").get<std::string>(), *task_id);
                        return error_reply(409, "task_params_rejected",
                            nlohmann::json {
                                { "index", index },
                                { "type", validation.normalized.at("type") },
                            });
                    }
                    spdlog::info("单条目参数热更新已下发: index={} type={} task_id={}", index,
                        validation.normalized.at("type").get<std::string>(), *task_id);
                    live = true;
                }
            }
            current_queue.at(index) = validation.normalized;
            const config::ApplyResult applied = config_store->apply_task_queue(current_queue);
            if (!applied.ok) {
                spdlog::warn("任务参数写入失败: {}", applied.error);
                return error_reply(applied.status, applied.code, applied.params);
            }
            spdlog::info("任务参数已保存: index={} type={} live={}", index,
                validation.normalized.at("type").get<std::string>(), live);
            return json_reply(200,
                nlohmann::json {
                    { "index", index },
                    { "entry", validation.normalized },
                    { "live", live },
                });
        };
        // M3：运行跟踪与事件归一化（drain 线程更新 tracker；status 只读当前链）
        task_tracker = std::make_unique<tasks::TaskRunTracker>();
        event_normalizer = std::make_unique<bus::EventNormalizer>(*task_tracker);

        // M2：status 钩子——core 状态如实上报（001 REST 草案 + core_mode 字段）。
        // core_mode 为装配槽写入的实际值（native / stub）；current_chain 由 M3
        // tracker 填充当前运行链名，空闲为 null
        http_config.get_status = [this]() -> http::ConfigReply {
            std::lock_guard lock(runtime_mutex);
            if (!core_adapter) {
                return error_reply(503, "core_not_ready");
            }
            const bool connected = core_adapter->connected();
            const bool running = core_adapter->running();
            // 空闲语义优先于 Tracker 短暂滞后：core 已停但停止事件仍在 bus
            // 队列中时，current_chain 也必须为 null（001 status 契约）。
            const std::optional<std::string> current_chain
                = running && task_tracker ? task_tracker->current_chain() : std::nullopt;
            nlohmann::json active_tasks = nlohmann::json::array();
            if (running && task_tracker) {
                for (const tasks::ActiveTaskInfo& task : task_tracker->active_tasks()) {
                    active_tasks.push_back({
                        { "index", task.index },
                        { "type", task.type },
                        { "task_id", task.task_id },
                        { "status", task.status },
                    });
                }
            }
            const nlohmann::json body = {
                { "webui_version", kWebUiVersion },
                { "core_mode", core_mode },
                { "core_version", core_adapter->version() },
                { "core_loaded", true },
                { "connected", connected },
                { "running", running },
                { "current_chain", current_chain ? nlohmann::json(*current_chain) : nlohmann::json(nullptr) },
                { "active_tasks", std::move(active_tasks) },
            };
            return { 200, body.dump() };
        };
        // M2：connect 钩子——字段校验 + "先选项后连接"编排（001 接口节）。
        // 202 + call_id；结果经 WS async_call 帧（async_call_id 关联）回传
        http_config.connect = [this](const std::string& body) -> http::ConfigReply {
            std::lock_guard lock(runtime_mutex);
            if (!core_adapter) {
                return error_reply(503, "core_not_ready");
            }
            const nlohmann::json parsed
                = nlohmann::json::parse(body, nullptr, /*allow_exceptions=*/false);
            if (parsed.is_discarded()) {
                spdlog::warn("POST /api/connect 请求体不是合法 JSON");
                return error_reply(400, "invalid_json");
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
                spdlog::warn("POST /api/connect 缺少必填字段（adb_path/address/client_type）");
                return error_reply(400, "missing_field");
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
                spdlog::info("POST /api/connect 拒绝：任务运行中（address={}）", *address);
                return error_reply(409, "task_running");
            }
            if (!core_adapter->set_instance_option(core::InstanceOptionKey::TouchMode, touch_mode)) {
                spdlog::warn("POST /api/connect 无效触控模式: touch_mode={}", touch_mode);
                return error_reply(400, "invalid_touch_mode");
            }
            if (!core_adapter->set_instance_option(
                    core::InstanceOptionKey::ClientType, *client_type)) {
                spdlog::warn("设置 client_type 选项被 core 拒绝: client_type={}", *client_type);
            }
            // 可选 extras（M2 Native 轮 D-c）：touch mode 对应 control-unit 的附加
            // 配置对象，透传 AsstSetConnectionExtras（name = touch_mode 取值）——
            // MaaFw（MaaLinuxControlUnit）与 MumuExtras 等依赖此通道。
            // 时序：实例选项后、连接前（001 接口节约定）
            if (const auto it = parsed.find("extras"); it != parsed.end()) {
                if (!it->is_object()
                    || !core_adapter->set_connection_extras(touch_mode, *it)) {
                    spdlog::warn("POST /api/connect extras 无效或被 core 拒绝（touch_mode={}）",
                        touch_mode);
                    return error_reply(400, "invalid_extras");
                }
            }
            const core::AsyncCallId call_id = core_adapter->async_connect(
                core::ConnectParams { *adb_path, *address, connect_config });
            if (call_id <= core::kInvalidAsyncCallId) {
                spdlog::warn("POST /api/connect 提交 core 失败: address={} adb_path={}", *address,
                    *adb_path);
                return error_reply(502, "connect_submit_failed");
            }
            spdlog::info("连接请求已提交: address={} adb_path={} client_type={} touch_mode={} "
                         "config={} call_id={}",
                *address, *adb_path, *client_type, touch_mode, connect_config, call_id);
            return { 202, nlohmann::json { { "call_id", call_id } }.dump() };
        };

        // M3：start 编排（002）：配置队列校验 → tasks 层按序 append / start，
        // 失败回滚 core 待跑队列；结果码由 app 映射为 REST 错误体。
        http_config.start = [this]() -> http::ConfigReply {
            std::lock_guard lock(runtime_mutex);
            if (!core_adapter) {
                return error_reply(503, "core_not_ready");
            }
            nlohmann::json queue = nlohmann::json::array();
            const nlohmann::json doc = config_store->document();
            if (const auto it = doc.find("task_queue"); it != doc.end() && !it->is_null()) {
                if (!it->is_array()) {
                    spdlog::warn("POST /api/start 失败：配置 task_queue 不是数组");
                    return error_reply(500, "invalid_task_queue");
                }
                queue = *it;
            }
            const tasks::QueueValidation validation = tasks::validate_task_queue(queue);
            if (!validation.ok) {
                spdlog::warn("POST /api/start 失败：任务队列条目无效: index={} field={} reason={}",
                    validation.index, validation.field, validation.reason);
                return invalid_entry_reply(500, validation.index, validation.field,
                    validation.reason);
            }
            const tasks::StartQueueResult result
                = tasks::start_task_queue(*core_adapter, validation.normalized, task_tracker.get());
            switch (result.error) {
            case tasks::StartQueueError::None: {
                std::string ids;
                for (const tasks::AppendedTask& task : result.tasks) {
                    if (!ids.empty()) {
                        ids += ", ";
                    }
                    ids += task.type + "#" + std::to_string(task.task_id);
                }
                spdlog::info("任务队列已启动: 启用 {} 条 [{}]", result.appended, ids);
                return json_reply(202, nlohmann::json { { "started", true } });
            }
            case tasks::StartQueueError::TaskRunning:
                spdlog::info("POST /api/start 拒绝：已有任务运行中");
                return error_reply(409, "task_running");
            case tasks::StartQueueError::NotConnected:
                spdlog::warn("POST /api/start 拒绝：尚未连接设备");
                return error_reply(409, "not_connected");
            case tasks::StartQueueError::NoEnabledTasks:
                spdlog::info("POST /api/start 拒绝：队列中没有启用的任务");
                return error_reply(409, "no_enabled_tasks");
            case tasks::StartQueueError::AppendFailed:
                spdlog::warn("POST /api/start 失败：追加任务被 core 拒绝: index={} type={}",
                    result.index, result.type);
                return error_reply(502, "task_append_failed",
                    nlohmann::json { { "index", result.index }, { "type", result.type } });
            case tasks::StartQueueError::StartFailed:
                spdlog::warn("POST /api/start 失败：core 启动失败（已回滚待跑队列）");
                return error_reply(502, "start_failed");
            }
            return error_reply(500, "internal");
        };

        // M3：stop（002）：立即受理 AsstStop（只发停止标记，不阻塞等 core 线程收尾）；
        // 异步收敛以 WS task_chain(stopped) 与 status.running 翻 false 为准。
        http_config.stop = [this]() -> http::ConfigReply {
            std::lock_guard lock(runtime_mutex);
            if (!core_adapter) {
                return error_reply(503, "core_not_ready");
            }
            if (!core_adapter->running()) {
                spdlog::info("POST /api/stop 拒绝：当前没有运行中的任务");
                return error_reply(409, "not_running");
            }
            if (!core_adapter->stop()) {
                // 自然完成与 stop 竞态：按当前状态如实报
                if (!core_adapter->running()) {
                    spdlog::info("POST /api/stop 与自然完成竞态：任务已停止");
                    return error_reply(409, "not_running");
                }
                spdlog::warn("POST /api/stop 失败：core 未受理停止请求");
                return error_reply(502, "stop_failed");
            }
            spdlog::info("已提交停止请求（等待 core 异步收敛）");
            return json_reply(202, nlohmann::json { { "stopping", true } });
        };

        // M3：截图（001 接口表）：强制刷新后返回二进制 PNG（成功 image/png，
        // 错误统一 JSON 错误体）。慢截图不持 runtime_mutex——仅在锁内快照
        // adapter 指针，避免拖住 status/start/stop；adapter 生命周期由停机序保证
        // （HTTP 停止并 join handler 后才析构）。
        http_config.get_screenshot = [this]() -> http::ConfigReply {
            core::MaaCoreAdapter* adapter = nullptr;
            {
                std::lock_guard lock(runtime_mutex);
                if (!core_adapter) {
                    return error_reply(503, "core_not_ready");
                }
                adapter = core_adapter.get();
            }
            if (!adapter->connected()) {
                return error_reply(409, "not_connected");
            }
            const auto image = adapter->screencap(/*force_refresh=*/true);
            if (!image || image->empty()) {
                spdlog::warn("截图失败：core 未返回有效图像");
                return error_reply(502, "screenshot_failed");
            }
            spdlog::debug("截图成功: {} 字节", image->size());
            return { 200,
                std::string(
                    reinterpret_cast<const char*>(image->data()), image->size()),
                "image/png" };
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
        event_bus->start();

        // ---- [M2 · core 装配：Native 优先，失败按来源分派（D-a）]----
        // 回调只投递（规则 3）：on_message = publish_raw（拷贝 + 无锁入队，零解析零阻塞）。
        // Native 装载消费探测命中结果（002 条目②）：lib_path/resource_root 来自
        // CoreDirProbe，user_dir = 数据根目录（debug/asst.log 与 events.log 同住
        // debug/，cache/ 落数据根目录）。装载需数秒（全量资源）——装载窗口内
        // core_adapter 未发布，/api/status 由空指针检查 503 兜底
        bus::EventBus* const bus_ptr = event_bus.get();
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

DaemonApp::DaemonApp(std::filesystem::path data_dir, const DaemonOptions& options)
    : impl_(std::make_unique<Impl>(std::move(data_dir), options))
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
