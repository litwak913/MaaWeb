#include "http/http_api.h"

#include "config/config_store.h"
#include "core/maa_core_adapter.h"
#include "http/http_reply.h"
#include "main/version.h"
#include "recognition/recognition_store.h"
#include "tasks/connect_request.h"
#include "tasks/queue_control.h"
#include "tasks/task_executor.h"

#include <spdlog/spdlog.h>

#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace maaweb::webui::http {

void bind_recognition_api(HttpServerConfig& config, app::DaemonContext ctx,
    const std::filesystem::path& data_dir)
{
    const auto get = [ctx, data_dir](recognition::Kind kind) -> ApiReply {
        std::string client;
        std::string mode;
        {
            std::lock_guard lock(ctx.runtime_mutex);
            if (!ctx.core_adapter)
                return error_reply(503, "core_not_ready");
            mode = ctx.core_adapter->mode();
            client = config::doc_client_type(ctx.config_store.document());
        }
        return json_reply(200, recognition::read_snapshot(data_dir, client, mode, kind));
    };
    config.get_recruit = std::bind_front(get, recognition::Kind::Recruit);
    config.get_operbox = std::bind_front(get, recognition::Kind::OperBox);
    config.get_depot = std::bind_front(get, recognition::Kind::Depot);
}

namespace {

    // 直接启动和等待连接共用一次预检。准备结果随选区传递，不写回已保存队列。
    std::optional<ApiReply> prepare_fights(const app::DaemonContext& ctx, std::unique_lock<std::mutex>& lock,
        const nlohmann::json& doc, const nlohmann::json& queue, tasks::StartSelection& selection,
        const nlohmann::json& stone_once, nlohmann::json& skipped)
    {
        const auto client = config::doc_client_type(doc);
        std::map<std::size_t, int> stones;
        for (const auto& item : stone_once) {
            if (!item.contains("index") || !item.at("index").is_number_unsigned()
                || item.at("index") >= queue.size() || !item.contains("count")
                || !item.at("count").is_number_integer() || item.at("count") < 1
                || item.at("count") > 999 || !item.contains("entry"))
                return error_reply(400, "invalid_start_request");
            const auto index = item.at("index").get<std::size_t>();
            if (!tasks::in_start_selection(queue, selection, index)
                || queue.at(index).at("type") != "Fight" || queue.at(index) != item.at("entry")
                || queue.at(index).at("params").value("stone", 0) != 0
                || !stones.emplace(index, item.at("count").get<int>()).second)
                return error_reply(400, "invalid_start_request");
        }
        std::vector<std::size_t> fights;
        bool need_depot = false;
        std::size_t selected = 0;
        for (std::size_t i = 0; i < queue.size(); ++i) {
            if (!tasks::in_start_selection(queue, selection, i))
                continue;
            ++selected;
            const auto& entry = queue.at(i);
            if (entry.at("type") != "Fight")
                continue;
            fights.push_back(i);
            if (entry.contains("gui") && entry.at("gui").contains("fight")
                && entry.at("gui").at("fight").contains("inventory_target"))
                need_depot = true;
        }
        if (!fights.empty()) {
            const std::string mode(ctx.core_adapter->mode());
            // 活动源冷启动可能等待网络。重新加锁后验证配置、客户端和启动互斥。
            lock.unlock();
            const auto catalog = ctx.stage_catalog ? ctx.stage_catalog->snapshot()
                                                   : resources::StageCatalog({ }, [client] { return client; }).snapshot();
            const auto depot = need_depot ? recognition::read_snapshot(ctx.data_dir, client, mode)
                                          : nlohmann::json::object();
            lock.lock();
            if (!ctx.core_adapter)
                return error_reply(503, "core_not_ready");
            if (ctx.core_adapter->running() || ctx.start_coordinator.pending())
                return error_reply(409, "task_running");
            const auto current = ctx.config_store.document();
            if (catalog.at("client_type") != client || config::doc_client_type(current) != client
                || current.value("task_queue", nlohmann::json()) != doc.value("task_queue", nlohmann::json())
                || current.value("connection", nlohmann::json()) != doc.value("connection", nlohmann::json()))
                return error_reply(409, "task_structure_locked");
            for (const auto index : fights) {
                auto run = tasks::resolve_fight(queue.at(index), catalog, depot, stones[index]);
                if (!run.skip.empty()) {
                    skipped.push_back(index);
                    const auto ts = catalog.at("now");
                    spdlog::info("跳过理智作战 index={} kind={}", index, run.skip);
                    if (ctx.publish_skip)
                        ctx.publish_skip({
                            { "ts", ts },
                            { "task_chain", "Fight" },
                            { "task_id", 0 },
                            { "kind", run.skip },
                            { "level", run.skip == "fight_inventory_unavailable" ? "warning" : "info" },
                            { "params", { { "index", index } } },
                        });
                }
                selection.fights.emplace(index, std::move(run));
            }
        }
        if (skipped.size() == selected)
            return error_reply(409, "no_runnable_tasks");
        return std::nullopt;
    }

    ApiReply start_tasks(app::DaemonContext ctx, const std::string& body,
        std::optional<nlohmann::json> tool)
    {
        std::unique_lock lock(ctx.runtime_mutex);
        if (!ctx.core_adapter) {
            return error_reply(503, "core_not_ready");
        }
        auto skipped = nlohmann::json::array();
        const auto accepted = [&](nlohmann::json body) {
            if (!skipped.empty())
                body["skipped_indices"] = skipped;
            return json_reply(202, body);
        };
        const auto start_reply = [&](const tasks::StartQueueResult& result) -> ApiReply {
            using tasks::StartQueueError;
            const auto code = tasks::start_queue_error_code(result.error);
            switch (result.error) {
            case StartQueueError::None:
                return accepted({ { "started", true } });
            case StartQueueError::TaskRunning:
            case StartQueueError::NotConnected:
            case StartQueueError::NoEnabledTasks:
                spdlog::info("POST /api/start 拒绝：{}", code);
                return error_reply(409, code);
            case StartQueueError::InfrastPlanUnavailable:
                spdlog::warn("POST /api/start 拒绝：基建方案不可用 index={}", result.index);
                return error_reply(409, code, result.error_params());
            case StartQueueError::UnknownTaskType:
                spdlog::warn("POST /api/start 拒绝：选区含未注册任务类型 index={} type={}",
                    result.index, result.type);
                return error_reply(409, code, result.error_params());
            case StartQueueError::AppendFailed:
            case StartQueueError::StartFailed:
                return error_reply(502, code, result.error_params());
            case StartQueueError::IndexOutOfRange:
                spdlog::warn("POST /api/start 拒绝：任务下标越界 index={}", result.index);
                return error_reply(404, code, result.error_params());
            }
            return error_reply(500, "internal");
        };
        if (ctx.core_adapter->running() || ctx.start_coordinator.pending()) {
            return start_reply({ tasks::StartQueueError::TaskRunning });
        }
        // 可选 body：{ mode: "all" | "once" | "from_here", index }。
        // 空 body 等价 all（兼容既有调用方）；once/from_here 必须带非负整数 index。
        tasks::StartSelection selection;
        auto stone_once = nlohmann::json::array();
        auto expedite_once = nlohmann::json::array();
        if (!body.empty()) {
            const nlohmann::json parsed
                = nlohmann::json::parse(body, nullptr, /*allow_exceptions=*/false);
            if (parsed.is_discarded() || !parsed.is_object()) {
                spdlog::warn("POST /api/start 请求体不是合法 JSON 对象");
                return error_reply(400, "invalid_start_request");
            }
            if (parsed.contains("fight_stone_once")) {
                stone_once = parsed.at("fight_stone_once");
                if (!stone_once.is_array())
                    return error_reply(400, "invalid_start_request");
            }
            if (parsed.contains("recruit_expedite_once")) {
                expedite_once = parsed.at("recruit_expedite_once");
                if (!expedite_once.is_array())
                    return error_reply(400, "invalid_start_request");
            }
            const auto mode_it = parsed.find("mode");
            std::string mode = "all";
            if (mode_it != parsed.end()) {
                if (!mode_it->is_string()) {
                    return error_reply(400, "invalid_start_request");
                }
                mode = mode_it->get<std::string>();
            }
            if (mode == "all") {
                selection = { tasks::StartSelectionKind::AllEnabled, 0 };
            } else if (mode == "once" || mode == "from_here") {
                const auto index_it = parsed.find("index");
                if (index_it == parsed.end() || !index_it->is_number_integer()
                    || index_it->get<std::int64_t>() < 0) {
                    spdlog::warn("POST /api/start mode={} 缺少合法 index", mode);
                    return error_reply(400, "invalid_start_request");
                }
                selection.kind = mode == "once" ? tasks::StartSelectionKind::Once
                                                : tasks::StartSelectionKind::FromHere;
                selection.index = static_cast<std::size_t>(index_it->get<std::int64_t>());
            } else {
                spdlog::warn("POST /api/start 未知 mode: {}", mode);
                return error_reply(400, "invalid_start_request");
            }
        }
        const nlohmann::json doc = ctx.config_store.document();
        nlohmann::json queue;
        if (tool) {
            selection.tool = true;
            queue = std::move(*tool);
        } else if (const auto error = tasks::normalized_current_queue(doc, queue)) {
            return queue_error_reply(*error);
        }
        if (const auto check = tasks::validate_start_selection(queue, selection); !check.ok()) {
            return start_reply(check);
        }
        // 加急许可仅本轮有效：只接受本次选区内、与已保存条目快照一致的 Recruit，且不写回配置。
        // 已保存队列在规范化时已丢弃 params.expedite，因此带该键的快照必然不匹配。
        for (const auto& item : expedite_once) {
            if (!item.contains("index") || !item.at("index").is_number_unsigned()
                || item.at("index") >= queue.size() || !item.contains("entry"))
                return error_reply(400, "invalid_start_request");
            const auto index = item.at("index").get<std::size_t>();
            if (!tasks::in_start_selection(queue, selection, index)
                || queue.at(index).at("type") != "Recruit" || queue.at(index) != item.at("entry")
                || !selection.recruit_expedite_once.insert(index).second)
                return error_reply(400, "invalid_start_request");
        }
        // 自定义基建方案预检：只校验不改写，追加前由 start_task_queue 再次解析为绝对路径。
        for (std::size_t i = 0; i < queue.size(); ++i) {
            if (!tasks::in_start_selection(queue, selection, i)
                || queue.at(i).at("type") != "Infrast") {
                continue;
            }
            auto params = queue.at(i).at("params");
            if (const auto failure
                = tasks::normalize_infrast_params(params, ctx.infrast_resolver)) {
                spdlog::warn("POST /api/start 拒绝：基建方案无效 index={} field={} reason={}", i,
                    failure->field, failure->reason);
                return error_reply(409, "infrast_plan_unavailable",
                    nlohmann::json { { "index", i } });
            }
        }
        const auto client = config::doc_client_type(doc);
        const tasks::TaskContext task_context { client, config::doc_is_pc_connection(doc) };
        if (auto error = prepare_fights(ctx, lock, doc, queue, selection, stone_once, skipped))
            return *error;
        if (ctx.core_adapter->connected()) {
            return start_reply(tasks::start_task_queue(*ctx.core_adapter, queue, ctx.task_tracker,
                selection, task_context, ctx.infrast_resolver));
        }
        core::AsyncCallId call_id = core::kInvalidAsyncCallId;
        switch (ctx.start_coordinator.begin(queue, selection, call_id)) {
        case tasks::ConnectSubmitError::None:
            spdlog::info("POST /api/start：已用保存的 connection 配置提交自动连接 call_id={}", call_id);
            return accepted({ { "started", false }, { "connecting", true }, { "call_id", call_id } });
        case tasks::ConnectSubmitError::InvalidAdbPath:
        case tasks::ConnectSubmitError::NotConfigured:
        case tasks::ConnectSubmitError::InvalidTouchMode:
        case tasks::ConnectSubmitError::InvalidExtras:
            spdlog::warn("POST /api/start 拒绝：connection 配置缺失或无效");
            return error_reply(409, "connection_not_configured");
        case tasks::ConnectSubmitError::SubmitFailed:
            spdlog::warn("POST /api/start 失败：自动连接提交 core 失败");
            return error_reply(502, "connect_submit_failed");
        }
        return error_reply(500, "internal");
    }

} // namespace

ApiReply start_tool(app::DaemonContext ctx, std::string_view type, nlohmann::json params)
{
    return start_tasks(std::move(ctx), {}, nlohmann::json::array({
        { { "type", type }, { "enabled", true }, { "params", std::move(params) } },
    }));
}

void bind_control_api(HttpServerConfig& config, app::DaemonContext ctx)
{
    config.get_status = [ctx]() -> ApiReply {
        std::lock_guard lock(ctx.runtime_mutex);
        if (!ctx.core_adapter) {
            return error_reply(503, "core_not_ready");
        }
        const bool connected = ctx.core_adapter->connected();
        const bool running = ctx.core_adapter->running();
        const bool starting = ctx.start_coordinator.pending();
        const auto tool = starting ? ctx.start_coordinator.pending_tool_type()
                                   : running ? ctx.task_tracker.tool_type() : "";
        // 空闲语义优先于 Tracker 短暂滞后：core 已停但停止事件仍在 bus
        // 队列中时，current_chain 也必须为 null。
        const std::optional<std::string> current_chain
            = running ? ctx.task_tracker.current_chain() : std::nullopt;
        nlohmann::json active_tasks = nlohmann::json::array();
        if (running) {
            for (const tasks::ActiveTaskInfo& task : ctx.task_tracker.active_tasks()) {
                active_tasks.push_back({
                    { "index", task.index },
                    { "type", task.type },
                    { "task_id", task.task_id },
                    { "status", task.status },
                });
                if (task.fight && task.fight->stone_once > 0)
                    active_tasks.back()["stone_once"] = true;
                if (task.expedite_once)
                    active_tasks.back()["expedite_once"] = true;
            }
        }
        const nlohmann::json body = {
            { "webui_version", kWebUiVersion },
#ifdef _WIN32
            { "platform", "windows" },
#elif defined(__APPLE__)
            { "platform", "macos" },
#else
            { "platform", "linux" },
#endif
            { "core_mode", ctx.core_adapter->mode() },
            { "core_version", ctx.core_adapter->version() },
            { "core_loaded", true },
            { "connected", connected },
            { "running", running },
            { "starting", starting },
            { "run_source", running || starting ? nlohmann::json(tool.empty() ? "queue" : "tool") : nlohmann::json(nullptr) },
            { "tool_type", tool.empty() ? nlohmann::json(nullptr) : nlohmann::json(tool) },
            { "current_chain", current_chain ? nlohmann::json(*current_chain) : nlohmann::json(nullptr) },
            { "active_tasks", std::move(active_tasks) },
        };
        return { 200, body.dump() };
    };
    config.shutdown = [request_shutdown = ctx.request_shutdown] {
        if (request_shutdown) {
            request_shutdown();
        }
        spdlog::info("POST /api/shutdown 已触发优雅停机");
    };

    // 连接结果经 WS async_call 帧（async_call_id 关联）回传。
    config.connect = [ctx](const std::string& body) -> ApiReply {
        std::lock_guard lock(ctx.runtime_mutex);
        if (!ctx.core_adapter) {
            return error_reply(503, "core_not_ready");
        }
        const nlohmann::json parsed
            = nlohmann::json::parse(body, nullptr, /*allow_exceptions=*/false);
        if (parsed.is_discarded()) {
            spdlog::warn("POST /api/connect 请求体不是合法 JSON");
            return error_reply(400, "invalid_json");
        }
        tasks::ConnectRequest request;
        switch (tasks::parse_connect_request(parsed, ctx.config_store.document(), request)) {
        case tasks::ConnectParseError::None:
            break;
        case tasks::ConnectParseError::MissingField:
            return error_reply(400, "missing_field");
        case tasks::ConnectParseError::InvalidTouchMode:
            return error_reply(400, "invalid_touch_mode");
        case tasks::ConnectParseError::InvalidConfig:
            return error_reply(400, "invalid_config");
        case tasks::ConnectParseError::InvalidExtras:
            return error_reply(400, "invalid_extras");
        }
        // 已连接且空闲时允许重连。
        if (ctx.core_adapter->running() || ctx.start_coordinator.pending()) {
            spdlog::info("POST /api/connect 拒绝：任务运行中或自动连接启动中（address={}）",
                request.address);
            return error_reply(409, "task_running");
        }
        core::AsyncCallId call_id = core::kInvalidAsyncCallId;
        switch (tasks::submit_connect_request(*ctx.core_adapter, request, call_id)) {
        case tasks::ConnectSubmitError::None:
            break;
        case tasks::ConnectSubmitError::InvalidAdbPath:
            return error_reply(400, "invalid_adb_path");
        case tasks::ConnectSubmitError::NotConfigured:
            return error_reply(400, "missing_field");
        case tasks::ConnectSubmitError::InvalidTouchMode:
            return error_reply(400, "invalid_touch_mode");
        case tasks::ConnectSubmitError::InvalidExtras:
            return error_reply(400, "invalid_extras");
        case tasks::ConnectSubmitError::SubmitFailed:
            return error_reply(502, "connect_submit_failed");
        }
        spdlog::info("连接请求已提交: address={} adb_path={} client_type={} touch_mode={} "
                     "config={} call_id={}",
            request.address, request.adb_path, request.client_type, request.touch_mode,
            request.config, call_id);
        return json_reply(202, { { "call_id", call_id } });
    };

    config.start = [ctx](const std::string& body) { return start_tasks(ctx, body, std::nullopt); };
    config.start_recruit = [ctx] { return start_tool(ctx, "Recruit", recognition::recruit_params()); };
    config.start_operbox = [ctx] { return start_tool(ctx, "OperBox", nlohmann::json::object()); };
    config.start_depot = [ctx] { return start_tool(ctx, "Depot", nlohmann::json::object()); };

    // stop：立即受理 AsstStop（只发停止标记，不阻塞等 core 线程收尾）；
    // 异步收敛以 WS task_chain(stopped) 与 status.running 翻 false 为准。
    config.stop = [ctx]() -> ApiReply {
        std::lock_guard lock(ctx.runtime_mutex);
        if (!ctx.core_adapter) {
            return error_reply(503, "core_not_ready");
        }
        if (!ctx.core_adapter->running()) {
            if (ctx.start_coordinator.cancel_pending()) {
                spdlog::info("POST /api/stop：已取消自动连接启动（连接请求可能仍在后台完成）");
                return json_reply(
                    202, nlohmann::json { { "stopping", true }, { "cancelled", true } });
            }
            spdlog::info("POST /api/stop 拒绝：当前没有运行中的任务");
            return error_reply(409, "not_running");
        }
        if (!ctx.core_adapter->stop()) {
            // 自然完成与 stop 竞态：按当前状态如实报
            if (!ctx.core_adapter->running()) {
                spdlog::info("POST /api/stop 与自然完成竞态：任务已停止");
                return error_reply(409, "not_running");
            }
            spdlog::warn("POST /api/stop 失败：core 未受理停止请求");
            return error_reply(502, "stop_failed");
        }
        spdlog::info("已提交停止请求（等待 core 异步收敛）");
        return json_reply(202, nlohmann::json { { "stopping", true } });
    };

    // disconnect——空闲态断开当前设备连接（运行中/自动连接启动中拒绝）；
    // 断开后下次 start 按保存配置自动重连，或由连接页显式重连。
    config.disconnect = [ctx]() -> ApiReply {
        std::lock_guard lock(ctx.runtime_mutex);
        if (!ctx.core_adapter) {
            return error_reply(503, "core_not_ready");
        }
        if (ctx.core_adapter->running() || ctx.start_coordinator.pending()) {
            spdlog::info("POST /api/disconnect 拒绝：任务运行中或自动连接启动中");
            return error_reply(409, "task_running");
        }
        if (!ctx.core_adapter->connected()) {
            spdlog::info("POST /api/disconnect 拒绝：当前未连接设备");
            return error_reply(409, "not_connected");
        }
        if (!ctx.core_adapter->disconnect()) {
            spdlog::warn("POST /api/disconnect 失败：core 未受理断开请求");
            return error_reply(502, "disconnect_failed");
        }
        // core 实例重建后 TaskId 从 1 重新计数：清空旧实例的运行映射防下轮 id 碰撞
        ctx.task_tracker.reset();
        spdlog::info("已断开设备连接");
        return json_reply(200, nlohmann::json { { "disconnected", true } });
    };

    // 截图：强制刷新后返回二进制 PNG（成功 image/png，
    // 错误统一 JSON 错误体）。慢截图不持 runtime_mutex——仅在锁内快照
    // adapter 指针，避免拖住 status/start/stop；adapter 生命周期由停机序保证
    // （HTTP 停止并 join handler 后才析构）。
    config.get_screenshot = [ctx]() -> ApiReply {
        core::MaaCoreAdapter* adapter = nullptr;
        {
            std::lock_guard lock(ctx.runtime_mutex);
            if (!ctx.core_adapter) {
                return error_reply(503, "core_not_ready");
            }
            adapter = ctx.core_adapter.get();
        }
        if (!adapter->connected()) {
            return error_reply(409, "not_connected");
        }
        const auto image = adapter->screencap(/*force_refresh=*/true);
        if (!image || image->empty()) {
            // 截图期间被并发 disconnect：CoreNative 已等截图与断开来去有序，此处按未连接如实报
            if (!adapter->connected()) {
                return error_reply(409, "not_connected");
            }
            spdlog::warn("截图失败：core 未返回有效图像");
            return error_reply(502, "screenshot_failed");
        }
        spdlog::debug("截图成功: {} 字节", image->size());
        return { 200,
            std::string(
                reinterpret_cast<const char*>(image->data()), image->size()),
            "image/png" };
    };
}

} // namespace maaweb::webui::http
