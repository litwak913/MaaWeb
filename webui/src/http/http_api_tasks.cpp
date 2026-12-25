#include "http/http_api.h"

#include "config/config_store.h"
#include "http/http_reply.h"
#include "tasks/queue_control.h"
#include "tasks/task_registry.h"
#include "tasks/task_queue.h"
#include "tasks/task_registry.h"

#include <spdlog/spdlog.h>

#include <mutex>
#include <utility>
#include <vector>

namespace maaweb::webui::http {

void bind_tasks_api(HttpServerConfig& config, const app::DaemonContext& ctx_ref)
{
    const app::DaemonContext ctx = ctx_ref;

    config.get_task_types = []() -> ConfigReply {
        return json_reply(200, tasks::describe_task_types());
    };
    config.get_tasks = [ctx]() -> ConfigReply {
        const nlohmann::json doc = ctx.config_store.document();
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
    config.put_tasks = [ctx](const std::string& body) -> ConfigReply {
        std::lock_guard lock(ctx.runtime_mutex);
        if (ctx.start_coordinator.pending()) {
            spdlog::warn("PUT /api/tasks 拒绝：自动连接启动进行中");
            return error_reply(409, "task_running");
        }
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
        if (ctx.core_adapter && ctx.core_adapter->running()) {
            nlohmann::json current_queue;
            if (const auto queue_error
                = tasks::normalized_current_queue(ctx.config_store, current_queue)) {
                return queue_error_reply(500, *queue_error);
            }
            if (!tasks::same_queue_structure(current_queue, validation.normalized)) {
                spdlog::warn("PUT /api/tasks 拒绝：运行中任务队列结构不可变");
                return error_reply(409, "task_structure_locked");
            }
            const std::string client_type
                = config::doc_client_type(ctx.config_store.document());
            if (const auto live_error = tasks::apply_live_param_changes(
                    ctx.core_adapter.get(), ctx.task_tracker, current_queue,
                    validation.normalized, live_indices, client_type)) {
                return queue_error_reply(409, *live_error);
            }
        }
        const config::ApplyResult applied
            = ctx.config_store.apply_task_queue(validation.normalized);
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
    config.put_task_params
        = [ctx](std::size_t index, const std::string& body) -> ConfigReply {
        std::lock_guard lock(ctx.runtime_mutex);
        if (ctx.start_coordinator.pending()) {
            spdlog::warn("PUT /api/tasks/{}/params 拒绝：自动连接启动进行中", index);
            return error_reply(409, "task_running");
        }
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
        if (const auto queue_error
            = tasks::normalized_current_queue(ctx.config_store, current_queue)) {
            return queue_error_reply(500, *queue_error);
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
        if (ctx.core_adapter && ctx.core_adapter->running()
            && validation.normalized.at("enabled").get<bool>()) {
            const std::optional<std::int64_t> task_id
                = ctx.task_tracker.active_task_id(index);
            if (task_id) {
                const std::string client_type
                    = config::doc_client_type(ctx.config_store.document());
                const nlohmann::json live_params = tasks::with_derived_task_params(
                    validation.normalized.at("type").get<std::string>(),
                    validation.normalized.at("params"), client_type);
                if (!ctx.core_adapter->set_task_params(static_cast<core::TaskId>(*task_id),
                        live_params)) {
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
        const config::ApplyResult applied = ctx.config_store.apply_task_queue(current_queue);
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
}

} // namespace maaweb::webui::http
