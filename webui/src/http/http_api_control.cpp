#include "http/http_api.h"

#include "config/config_store.h"
#include "core/maa_core_adapter.h"
#include "http/http_reply.h"
#include "main/version.h"
#include "recognition/recognition_store.h"
#include "schedule/game_calendar.h"
#include "schedule/preview.h"
#include "tasks/connect_request.h"
#include "tasks/entry_decision.h"
#include "tasks/queue_control.h"
#include "tasks/task_executor.h"
#include "util/clock.h"

#include <spdlog/spdlog.h>

#include <charconv>
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <utility>

namespace maaweb::webui::http {

void bind_recognition_api(HttpServerConfig& config, const app::DaemonContext& ctx)
{
    const auto get = [ctx](recognition::Kind kind) -> ApiReply {
        std::string client;
        std::string mode;
        {
            std::lock_guard lock(ctx.runtime_mutex);
            if (!ctx.core_adapter)
                return error_reply(503, "core_not_ready");
            mode = ctx.core_adapter->mode();
            client = config::doc_client_type(ctx.config_store.document());
        }
        return json_reply(200, recognition::read_snapshot(ctx.data_dir, client, mode, kind));
    };
    config.get_recruit = std::bind_front(get, recognition::Kind::Recruit);
    config.get_operbox = std::bind_front(get, recognition::Kind::OperBox);
    config.get_depot = std::bind_front(get, recognition::Kind::Depot);
}

namespace {

    using Json = nlohmann::json;

    enum class QueueAction { Preview,
        Start };

    struct PreparedQueue {
        Json queue;
        tasks::StartSelection selection;
        tasks::TaskContext context;
        std::int64_t now = 0;
    };

    ApiReply queue_failure(const tasks::StartQueueResult& result)
    {
        using tasks::StartQueueError;
        const auto code = tasks::start_queue_error_code(result.error);
        switch (result.error) {
        case StartQueueError::TaskRunning:
        case StartQueueError::NotConnected:
        case StartQueueError::NoEnabledTasks:
        case StartQueueError::NoRunnableTasks:
            spdlog::info("队列预检或启动拒绝：{}", code);
            return error_reply(409, code);
        case StartQueueError::InfrastPlanUnavailable:
            spdlog::warn("基建方案不可用 index={}", result.index);
            return error_reply(409, code, result.error_params());
        case StartQueueError::UnknownTaskType:
            spdlog::warn("选区含未注册任务类型 index={} type={}", result.index, result.type);
            return error_reply(409, code, result.error_params());
        case StartQueueError::AppendFailed:
        case StartQueueError::StartFailed:
            return error_reply(502, code, result.error_params());
        case StartQueueError::IndexOutOfRange:
            spdlog::warn("任务下标越界 index={}", result.index);
            return error_reply(404, code, result.error_params());
        case StartQueueError::None:
            break;
        }
        return error_reply(500, "internal");
    }

    std::optional<ApiReply> check_start_state(const app::DaemonContext& ctx)
    {
        if (!ctx.core_adapter)
            return error_reply(503, "core_not_ready");
        if (ctx.core_adapter->running() || ctx.start_coordinator.pending())
            return queue_failure({ tasks::StartQueueError::TaskRunning });
        return std::nullopt;
    }

    bool parse_selection(const Json& request, tasks::StartSelection& selection)
    {
        const auto mode = request.find("mode");
        if (mode == request.end() || *mode == "all")
            return true;
        if (*mode != "once" && *mode != "from_here")
            return false;
        const auto index = request.find("index");
        if (index == request.end() || !index->is_number_integer()
            || !std::in_range<std::size_t>(index->get<std::int64_t>()))
            return false;
        selection.kind = *mode == "once" ? tasks::StartSelectionKind::Once
                                         : tasks::StartSelectionKind::FromHere;
        selection.index = index->get<std::size_t>();
        return true;
    }

    // 一次性加急和碎石仅接受选区内、与已保存条目快照一致的请求。
    bool parse_overrides(const Json& request, const Json& queue, tasks::StartSelection& selection,
        std::map<std::size_t, int>& stones)
    {
        for (const auto& item : request.value("recruit_expedite_once", Json::array())) {
            if (!item.contains("index") || !item.at("index").is_number_unsigned()
                || item.at("index") >= queue.size() || !item.contains("entry"))
                return false;
            const auto index = item.at("index").get<std::size_t>();
            if (!tasks::in_start_selection(queue, selection, index)
                || queue.at(index).at("type") != "Recruit" || queue.at(index) != item.at("entry")
                || !selection.recruit_expedite_once.insert(index).second)
                return false;
        }
        for (const auto& item : request.value("fight_stone_once", Json::array())) {
            if (!item.contains("index") || !item.at("index").is_number_unsigned()
                || item.at("index") >= queue.size() || !item.contains("count")
                || !item.at("count").is_number_integer() || item.at("count") < 1
                || item.at("count") > 999 || !item.contains("entry"))
                return false;
            const auto index = item.at("index").get<std::size_t>();
            if (!tasks::in_start_selection(queue, selection, index)
                || queue.at(index).at("type") != "Fight" || queue.at(index) != item.at("entry")
                || queue.at(index).at("params").value("stone", 0) != 0
                || !stones.emplace(index, item.at("count").get<int>()).second)
                return false;
        }
        return true;
    }

    // 预览和启动共用选区校验、资源快照及评估。此处不发布跳过事件，也不提交任务。
    std::optional<ApiReply> prepare_decisions(const app::DaemonContext& ctx,
        std::unique_lock<std::mutex>& lock, QueueAction action, const Json& request, PreparedQueue& plan)
    {
        auto& selection = plan.selection;
        auto& queue = plan.queue;
        if (!parse_selection(request, selection))
            return error_reply(400, "invalid_start_request");
        if (ctx.flush_task_records)
            ctx.flush_task_records();
        auto [doc, ids] = ctx.config_store.snapshot_for_start();
        if (!selection.tool) {
            if (const auto error = tasks::normalized_current_queue(doc, queue))
                return queue_error_reply(*error);
        }
        if (const auto check = tasks::validate_start_selection(queue, selection); !check.ok())
            return queue_failure(check);
        std::map<std::size_t, int> stones;
        if (!parse_overrides(request, queue, selection, stones))
            return error_reply(400, "invalid_start_request");

        plan.context = { config::doc_client_type(doc), config::doc_is_pc_connection(doc) };
        const auto& client = plan.context.client_type;
        const auto needs = tasks::decision_needs(queue, selection);
        auto catalog = Json::object();
        auto depot = Json::object();
        if (needs.catalog || needs.depot || needs.infrast) {
            // mode 仅标识本地快照目录。core 尚未发布时让库存决策按不可用处理。
            std::string mode;
            if (needs.depot && ctx.core_adapter)
                mode = ctx.core_adapter->mode();
            lock.unlock();
            if (needs.catalog)
                catalog = ctx.stage_catalog.snapshot();
            if (!mode.empty())
                depot = recognition::read_snapshot(ctx.data_dir, client, mode);
        }
        if (needs.catalog) {
            plan.now = catalog.at("now").get<std::int64_t>();
        } else {
            // 仅基建排班无需加载关卡或等待活动源，沿用预览与日志的同一时刻。
            plan.now = util::system_now_ms();
            catalog = { { "now", plan.now }, { "client_type", client },
                { "day_of_week", schedule::yj_day_of_week(plan.now, client) } };
        }
        selection.decisions = tasks::evaluate_selection(queue, selection, catalog, depot, stones);

        // 周排班通过后才读取方案并冻结下标，追加前再次展开绝对路径并复核。
        std::optional<tasks::InfrastQueueFailure> invalid_plan;
        if (needs.infrast) {
            for (auto& [i, decision] : selection.decisions) {
                if (queue.at(i).at("type") != "Infrast")
                    continue;
                if (auto failure = tasks::prepare_infrast_plan(queue.at(i), plan.now,
                        ctx.infrast_resolver, decision)) {
                    invalid_plan = { i, std::move(*failure) };
                    break;
                }
            }
        }

        // 所有快照都取自锁外。重新核对队列和连接后才能使用本轮决策或报告方案错误。
        if (!lock.owns_lock()) {
            lock.lock();
            if (action == QueueAction::Start) {
                if (auto error = check_start_state(ctx))
                    return error;
            }
            const auto [current, current_ids] = ctx.config_store.snapshot_for_start();
            if ((needs.catalog && catalog.at("client_type") != client)
                || config::doc_client_type(current) != client
                || current_ids != ids
                || current.value("task_queue", Json()) != doc.value("task_queue", Json())
                || current.value("connection", Json()) != doc.value("connection", Json()))
                return error_reply(409, "task_structure_locked");
        }
        if (invalid_plan) {
            const auto& [index, failure] = *invalid_plan;
            spdlog::warn("基建方案无效 index={} field={} reason={}", index, failure.field, failure.reason);
            return error_reply(409, "infrast_plan_unavailable", { { "index", index } });
        }
        if (!selection.tool && action == QueueAction::Start)
            selection.record_ids = std::move(ids);
        return std::nullopt;
    }

    Json decision_summary(std::size_t index, const tasks::EntryDecision& decision)
    {
        return { { "index", index }, { "skip", decision.skip }, { "level", decision.level } };
    }

    ApiReply preview_tasks(const app::DaemonContext& ctx, const std::string& mode, const std::string& index)
    {
        Json request = { { "mode", mode } };
        if (!index.empty()) {
            std::size_t value = 0;
            const auto end = index.data() + index.size();
            const auto result = std::from_chars(index.data(), end, value);
            if (result.ec != std::errc { } || result.ptr != end)
                return error_reply(400, "invalid_start_request");
            request["index"] = value;
        }
        PreparedQueue plan;
        {
            std::unique_lock lock(ctx.runtime_mutex);
            if (auto error = prepare_decisions(ctx, lock, QueueAction::Preview, request, plan))
                return *error;
        }
        auto entries = Json::array();
        for (const auto& [i, decision] : plan.selection.decisions) {
            auto entry = decision_summary(i, decision);
            entry["type"] = plan.queue.at(i).at("type");
            entry["run"] = decision.skip.empty();
            entry["overrides"] = decision.overrides;
            entry["note"] = decision.note;
            entry["next_due_at"] = decision.next_due_at;
            entry["next_change_at"] = decision.next_change_at;
            entries.push_back(std::move(entry));
        }
        return json_reply(200, schedule::preview(plan.now, plan.context.client_type, std::move(entries)));
    }

    ApiReply start_tasks(app::DaemonContext ctx, const std::string& body, std::optional<Json> tool)
    {
        std::unique_lock lock(ctx.runtime_mutex);
        if (auto error = check_start_state(ctx))
            return *error;
        const auto request = body.empty() ? Json::object() : Json::parse(body, nullptr, false);
        if (!request.is_object()
            || (request.contains("fight_stone_once") && !request.at("fight_stone_once").is_array())
            || (request.contains("recruit_expedite_once") && !request.at("recruit_expedite_once").is_array()))
            return error_reply(400, "invalid_start_request");

        PreparedQueue plan;
        if (tool) {
            plan.selection.tool = true;
            plan.queue = std::move(*tool);
        }
        if (auto error = prepare_decisions(ctx, lock, QueueAction::Start, request, plan))
            return *error;

        // 自动连接会接管 selection，先从本轮决策生成响应和跳过事件。
        auto& selection = plan.selection;
        const auto& queue = plan.queue;
        auto skipped = Json::array();
        auto decisions = Json::array();
        for (const auto& [index, decision] : selection.decisions) {
            if (!selection.tool)
                decisions.push_back(decision_summary(index, decision));
            const auto& kind = decision.skip.empty() ? decision.warning : decision.skip;
            if (kind.empty())
                continue;
            const auto& type = queue.at(index).at("type").get_ref<const std::string&>();
            if (!decision.skip.empty()) {
                skipped.push_back(index);
                spdlog::info("跳过任务 type={} index={} kind={}", type, index, kind);
            } else {
                spdlog::warn("任务启动告警 type={} index={} kind={}", type, index, kind);
            }
            if (ctx.publish_skip)
                ctx.publish_skip({
                    { "ts", plan.now },
                    { "task_chain", type },
                    { "task_id", 0 },
                    { "kind", kind },
                    { "level", decision.level },
                    { "params", { { "index", index } } },
                });
        }
        if (skipped.size() == selection.decisions.size())
            return error_reply(409, "no_runnable_tasks");
        const auto accepted = [&](Json response) {
            if (!skipped.empty())
                response["skipped_indices"] = std::move(skipped);
            if (!decisions.empty())
                response["decisions"] = std::move(decisions);
            return json_reply(202, response);
        };
        if (ctx.core_adapter->connected()) {
            const auto result = tasks::start_task_queue(*ctx.core_adapter, queue, ctx.task_tracker,
                selection, plan.context, ctx.infrast_resolver);
            if (!result.ok())
                return queue_failure(result);
            return accepted({ { "started", true } });
        }
        core::AsyncCallId call_id = core::kInvalidAsyncCallId;
        switch (ctx.start_coordinator.begin(queue, std::move(selection), call_id)) {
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
    return start_tasks(std::move(ctx), { }, nlohmann::json::array({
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
            : running              ? ctx.task_tracker.tool_type()
                                   : "";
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
                if (task.type == "Fight" && task.decision && task.decision->overrides.contains("stone"))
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

    config.get_schedule_preview = std::bind_front(preview_tasks, ctx);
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
