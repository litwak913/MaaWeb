#include "http/http_api.h"

#include "config/config_store.h"
#include "core/maa_core_adapter.h"
#include "http/http_reply.h"
#include "main/version.h"
#include "tasks/connect_request.h"
#include "tasks/task_executor.h"
#include "tasks/task_queue.h"

#include <spdlog/spdlog.h>

#include <chrono>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>

namespace maaweb::webui::http {

void bind_control_api(HttpServerConfig& config, const app::DaemonContext& ctx_ref)
{
    const app::DaemonContext ctx = ctx_ref;

    // M2：status 钩子——core 状态如实上报（001 REST 草案 + core_mode 字段）。
    // core_mode 为装配槽写入的实际值（native / stub）；current_chain 由 M3
    // tracker 填充当前运行链名，空闲为 null
    config.get_status = [ctx]() -> ConfigReply {
        std::lock_guard lock(ctx.runtime_mutex);
        if (!ctx.core_adapter) {
            return error_reply(503, "core_not_ready");
        }
        const bool connected = ctx.core_adapter->connected();
        const bool running = ctx.core_adapter->running();
        const bool starting = ctx.start_coordinator.pending();
        // 空闲语义优先于 Tracker 短暂滞后：core 已停但停止事件仍在 bus
        // 队列中时，current_chain 也必须为 null（001 status 契约）。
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
            }
        }
        const nlohmann::json body = {
            { "webui_version", kWebUiVersion },
            { "core_mode", ctx.core_mode },
            { "core_version", ctx.core_adapter->version() },
            { "core_loaded", true },
            { "connected", connected },
            { "running", running },
            { "starting", starting },
            { "current_chain", current_chain ? nlohmann::json(*current_chain) : nlohmann::json(nullptr) },
            { "active_tasks", std::move(active_tasks) },
        };
        return { 200, body.dump() };
    };
    // M4：POST /api/shutdown —— 壳/托盘退出通知 daemon 优雅停机。
    // 先返回 202 并让响应线程写回，再由短延迟异步触发 ShutdownSignal，
    // 避免 main 线程立即 stop HTTP 服务打断本次响应。
    config.shutdown = [ctx]() -> ConfigReply {
        if (ctx.request_shutdown) {
            auto callback = ctx.request_shutdown;
            std::thread([callback = std::move(callback)] {
                std::this_thread::sleep_for(std::chrono::milliseconds(80));
                callback();
            }).detach();
        }
        spdlog::info("POST /api/shutdown 已受理，daemon 将优雅停机");
        return json_reply(202, nlohmann::json { { "shutting_down", true } });
    };

    // M2：connect 钩子——字段校验 + "先选项后连接"编排（001 接口节）。
    // 202 + call_id；结果经 WS async_call 帧（async_call_id 关联）回传
    config.connect = [ctx](const std::string& body) -> ConfigReply {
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
        // 必填字段：非空字符串（adb_path/address）；client_type 不再由连接请求决定，
        // 统一读取全局游戏设置 game.client_type（请求里即使传入也忽略，防止双源分裂）
        const auto string_field = [&](const char* key) -> std::optional<std::string> {
            const auto it = parsed.find(key);
            if (it == parsed.end() || !it->is_string() || it->get_ref<const std::string&>().empty()) {
                return std::nullopt;
            }
            return it->get<std::string>();
        };
        const auto adb_path = string_field("adb_path");
        const auto address = string_field("address");
        if (!adb_path || !address) {
            spdlog::warn("POST /api/connect 缺少必填字段（adb_path/address）");
            return error_reply(400, "missing_field");
        }
        const std::string client_type = config::doc_client_type(ctx.config_store.document());
        // 可选字段缺省（Q13/Q14：config 默认 General、touch_mode 默认 adb——均透传 core）
        std::string touch_mode = "adb";
        std::string connect_config = "General";
        if (const auto it = parsed.find("touch_mode"); it != parsed.end() && it->is_string()) {
            touch_mode = it->get<std::string>();
        }
        if (const auto it = parsed.find("config"); it != parsed.end() && it->is_string()) {
            connect_config = it->get<std::string>();
        }
        // running / 自动连接启动中拒绝重连（重复 Start 由状态机拒绝——
        // 002 M3 验收同款语义）；已连接（idle）允许重复 connect = 重连语义
        if (ctx.core_adapter->running() || ctx.start_coordinator.pending()) {
            spdlog::info("POST /api/connect 拒绝：任务运行中或自动连接启动中（address={}）",
                *address);
            return error_reply(409, "task_running");
        }
        // 可选 extras（M2 Native 轮 D-c）：touch mode 对应 control-unit 的附加
        // 配置对象，透传 AsstSetConnectionExtras（name = touch_mode 取值）——
        // MaaFw（MaaLinuxControlUnit）与 MumuExtras 等依赖此通道。
        // 时序：实例选项后、连接前（001 接口节约定）
        tasks::ConnectRequest request;
        request.adb_path = *adb_path;
        request.address = *address;
        request.client_type = client_type;
        request.touch_mode = touch_mode;
        request.config = connect_config;
        if (const auto it = parsed.find("extras"); it != parsed.end()) {
            request.extras = *it;
        }
        core::AsyncCallId call_id = core::kInvalidAsyncCallId;
        switch (tasks::submit_connect_request(*ctx.core_adapter, request, call_id)) {
        case tasks::ConnectSubmitError::None:
            break;
        case tasks::ConnectSubmitError::InvalidTouchMode:
            return error_reply(400, "invalid_touch_mode");
        case tasks::ConnectSubmitError::InvalidExtras:
            spdlog::warn("POST /api/connect extras 无效或被 core 拒绝（touch_mode={}）",
                touch_mode);
            return error_reply(400, "invalid_extras");
        case tasks::ConnectSubmitError::SubmitFailed:
            spdlog::warn("POST /api/connect 提交 core 失败: address={} adb_path={}", *address,
                *adb_path);
            return error_reply(502, "connect_submit_failed");
        }
        spdlog::info("连接请求已提交: address={} adb_path={} client_type={} touch_mode={} "
                     "config={} call_id={}",
            *address, *adb_path, client_type, touch_mode, connect_config, call_id);
        return { 202, nlohmann::json { { "call_id", call_id } }.dump() };
    };

    // M3：start 编排（002）：配置队列校验 → tasks 层按序 append / start，
    // 失败回滚 core 待跑队列；结果码由 app 映射为 REST 错误体。
    config.start = [ctx](const std::string& body) -> ConfigReply {
        std::lock_guard lock(ctx.runtime_mutex);
        if (!ctx.core_adapter) {
            return error_reply(503, "core_not_ready");
        }
        if (ctx.core_adapter->running() || ctx.start_coordinator.pending()) {
            spdlog::info("POST /api/start 拒绝：已有任务运行中或正在自动连接启动");
            return error_reply(409, "task_running");
        }
        // 可选 body：{ mode: "all" | "once" | "from_here", index }。
        // 空 body 等价 all（兼容既有调用方）；once/from_here 必须带非负整数 index。
        tasks::StartSelection selection;
        if (!body.empty()) {
            const nlohmann::json parsed
                = nlohmann::json::parse(body, nullptr, /*allow_exceptions=*/false);
            if (parsed.is_discarded() || !parsed.is_object()) {
                spdlog::warn("POST /api/start 请求体不是合法 JSON 对象");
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
        nlohmann::json queue = nlohmann::json::array();
        const nlohmann::json doc = ctx.config_store.document();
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
        // 选区先校验再决定连接：空队列/越界不白发一次连接
        const tasks::StartQueueResult selection_check
            = tasks::validate_start_selection(validation.normalized, selection);
        if (selection_check.error == tasks::StartQueueError::IndexOutOfRange) {
            spdlog::warn("POST /api/start 拒绝：任务下标越界 index={}",
                selection_check.index);
            return error_reply(404, "task_not_found",
                nlohmann::json { { "index", selection_check.index } });
        }
        if (selection_check.error == tasks::StartQueueError::NoEnabledTasks) {
            spdlog::info("POST /api/start 拒绝：队列中没有启用的任务");
            return error_reply(409, "no_enabled_tasks");
        }
        if (!ctx.core_adapter->connected()) {
            // 未连接：按已保存 connection 配置自动连接，成功后由协调器启动同一快照队列
            core::AsyncCallId call_id = core::kInvalidAsyncCallId;
            const tasks::AutoStartError auto_error = ctx.start_coordinator.begin(
                validation.normalized, selection, call_id);
            switch (auto_error) {
            case tasks::AutoStartError::None:
                spdlog::info(
                    "POST /api/start：尚未连接，已用保存的 connection 配置提交自动连接 call_id={}",
                    call_id);
                return json_reply(202, nlohmann::json {
                                           { "started", false },
                                           { "connecting", true },
                                           { "call_id", call_id },
                                       });
            case tasks::AutoStartError::NotConfigured:
                spdlog::warn("POST /api/start 拒绝：尚未连接且未配置 connection");
                return error_reply(409, "connection_not_configured");
            case tasks::AutoStartError::InvalidTouchMode:
            case tasks::AutoStartError::InvalidExtras:
                spdlog::warn("POST /api/start 拒绝：已保存 connection 配置无效");
                return error_reply(409, "connection_not_configured");
            case tasks::AutoStartError::SubmitFailed:
                spdlog::warn("POST /api/start 失败：自动连接提交 core 失败");
                return error_reply(502, "connect_submit_failed");
            }
            return error_reply(500, "internal");
        }
        const std::string client_type = config::doc_client_type(doc);
        const tasks::StartQueueResult result
            = tasks::start_task_queue(*ctx.core_adapter, validation.normalized,
                &ctx.task_tracker, selection, client_type);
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
        case tasks::StartQueueError::IndexOutOfRange:
            spdlog::warn("POST /api/start 拒绝：任务下标越界 index={}", result.index);
            return error_reply(404, "task_not_found", nlohmann::json { { "index", result.index } });
        }
        return error_reply(500, "internal");
    };

    // M3：stop（002）：立即受理 AsstStop（只发停止标记，不阻塞等 core 线程收尾）；
    // 异步收敛以 WS task_chain(stopped) 与 status.running 翻 false 为准。
    config.stop = [ctx]() -> ConfigReply {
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

    // M3.5：disconnect——空闲态断开当前设备连接（运行中/自动连接启动中拒绝）；
    // 断开后下次 start 按保存配置自动重连，或由连接页显式重连。
    config.disconnect = [ctx]() -> ConfigReply {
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

    // M3：截图（001 接口表）：强制刷新后返回二进制 PNG（成功 image/png，
    // 错误统一 JSON 错误体）。慢截图不持 runtime_mutex——仅在锁内快照
    // adapter 指针，避免拖住 status/start/stop；adapter 生命周期由停机序保证
    // （HTTP 停止并 join handler 后才析构）。
    config.get_screenshot = [ctx]() -> ConfigReply {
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
