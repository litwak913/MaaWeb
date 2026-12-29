#include "http/http_api.h"

#include "config/config_store.h"
#include "http/http_reply.h"
#include "tasks/queue_control.h"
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
        nlohmann::json queue;
        if (const auto error = tasks::normalized_current_queue(ctx.config_store.document(), queue)) {
            return queue_error_reply(*error);
        }
        return json_reply(200, nlohmann::json { { "queue", queue } });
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
            const auto doc = ctx.config_store.document();
            nlohmann::json current_queue;
            if (const auto error = tasks::normalized_current_queue(doc, current_queue)) {
                return queue_error_reply(*error);
            }
            if (const auto error = tasks::apply_live_param_changes(*ctx.core_adapter,
                    ctx.task_tracker, current_queue, validation.normalized, live_indices,
                    config::doc_client_type(doc))) {
                return queue_error_reply(*error);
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
        const auto doc = ctx.config_store.document();
        nlohmann::json current_queue;
        if (const auto error = tasks::normalized_current_queue(doc, current_queue)) {
            return queue_error_reply(*error);
        }
        if (index >= current_queue.size()) {
            spdlog::warn("PUT /api/tasks/{}/params 任务不存在（当前 {} 条）", index,
                current_queue.size());
            return error_reply(404, "task_not_found", nlohmann::json { { "index", index } });
        }
        auto& entry = current_queue.at(index);
        entry["params"] = *params_it;
        tasks::EntryValidation validation = tasks::validate_task_entry(entry);
        if (!validation.ok) {
            spdlog::warn("PUT /api/tasks/{}/params 参数无效: field={} reason={}", index,
                validation.field, validation.reason);
            return invalid_entry_reply(400, index, validation.field, validation.reason);
        }
        entry = std::move(validation.normalized);
        bool live = false;
        if (ctx.core_adapter && ctx.core_adapter->running()) {
            if (const auto error = tasks::apply_live_task_params(*ctx.core_adapter,
                    ctx.task_tracker, index, entry, live, config::doc_client_type(doc))) {
                return queue_error_reply(*error);
            }
        }
        const config::ApplyResult applied = ctx.config_store.apply_task_queue(current_queue);
        if (!applied.ok) {
            spdlog::warn("任务参数写入失败: {}", applied.error);
            return error_reply(applied.status, applied.code, applied.params);
        }
        spdlog::info("任务参数已保存: index={} type={} live={}", index,
            entry.at("type").get<std::string>(), live);
        return json_reply(200,
            nlohmann::json {
                { "index", index },
                { "entry", entry },
                { "live", live },
            });
    };
}

} // namespace maaweb::webui::http
