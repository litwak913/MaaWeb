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

namespace {

    nlohmann::json unknown_entries_json(const std::vector<tasks::UnknownTaskEntry>& unknown)
    {
        nlohmann::json entries = nlohmann::json::array();
        for (const tasks::UnknownTaskEntry& item : unknown) {
            entries.push_back({ { "index", item.index }, { "type", item.type } });
        }
        return entries;
    }

} // namespace

void bind_tasks_api(HttpServerConfig& config, app::DaemonContext ctx)
{
    config.get_task_types = [] {
        return json_reply(200, tasks::describe_task_types());
    };
    config.get_tasks = [ctx]() -> ApiReply {
        nlohmann::json queue;
        std::vector<tasks::UnknownTaskEntry> unknown;
        if (const auto error
            = tasks::normalized_current_queue(ctx.config_store.document(), queue, &unknown)) {
            return queue_error_reply(*error);
        }
        return json_reply(200,
            nlohmann::json { { "queue", queue },
                { "unknown_entries", unknown_entries_json(unknown) } });
    };
    config.put_tasks = [ctx](const std::string& body) -> ApiReply {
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
        const auto doc = ctx.config_store.document();
        const tasks::TaskContext task_context { config::doc_client_type(doc),
            config::doc_is_pc_connection(doc) };
        // 整份保存按 Preserve：客户端回传队列时未登记类型原样保留，
        // 只有显式移除才会消失（前端提供「移除未知条目」入口）。
        tasks::QueueValidation validation = tasks::validate_task_queue(
            *queue_it, task_context, tasks::UnknownTaskType::Preserve);
        if (!validation.ok) {
            spdlog::warn("PUT /api/tasks 队列条目无效: index={} field={} reason={}",
                validation.index, validation.field, validation.reason);
            return invalid_entry_reply(400, validation.index, validation.field,
                validation.reason);
        }
        for (const tasks::UnknownTaskEntry& item : validation.unknown) {
            spdlog::warn("PUT /api/tasks 保留未注册任务类型: index={} type={}", item.index,
                item.type);
        }
        // 自定义基建方案：旧绝对路径在此改写为逻辑 ID，越界或越权路径拒绝落盘。
        if (const auto failure
            = tasks::normalize_infrast_queue(validation.normalized, ctx.infrast_resolver)) {
            spdlog::warn("PUT /api/tasks 基建方案无效: index={} field={} reason={}", failure->index,
                failure->failure.field, failure->failure.reason);
            return invalid_entry_reply(400, failure->index, failure->failure.field,
                failure->failure.reason);
        }
        const auto sources = parsed.find("source_indices");
        const auto* source_indices = sources == parsed.end() ? nullptr : &*sources;
        tasks::LiveParamUpdates updates;
        if (ctx.core_adapter && ctx.core_adapter->running()) {
            // 来源映射只用于结构编辑。运行中不允许同类型条目借此交换或清除记录。
            if (source_indices)
                return error_reply(409, "task_structure_locked");
            if (const auto error = updates.apply_changes(*ctx.core_adapter, ctx.task_tracker,
                    doc, validation.normalized, task_context, ctx.infrast_resolver)) {
                return queue_error_reply(*error);
            }
        }
        const config::ApplyResult applied
            = ctx.config_store.apply_task_queue(std::move(validation.normalized), source_indices);
        if (!applied.ok) {
            spdlog::warn("任务队列写入失败: {}", applied.error);
            return error_reply(applied.status, applied.code, applied.params);
        }
        const auto live_indices = updates.commit();
        spdlog::info("任务队列已保存: {} 条，热更新 {} 条", applied.saved.size(),
            live_indices.size());
        return json_reply(200,
            nlohmann::json {
                { "queue", applied.saved },
                { "live_indices", live_indices },
                { "unknown_entries", unknown_entries_json(validation.unknown) },
            });
    };
    // 运行中单条目改参（PUT /api/tasks/{index}/params）：整份替换 params；
    // 活动条目必须 core 受理（false → 409 且不落盘）；disabled/已完成仅落盘
    // （live=false，下次启动生效）。
    config.put_task_params
        = [ctx](std::size_t index, const std::string& body) -> ApiReply {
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
        const std::optional<nlohmann::json> old_gui
            = entry.contains("gui") ? std::optional<nlohmann::json>(entry.at("gui"))
                                    : std::nullopt;
        auto old_params = std::exchange(entry.at("params"), *params_it);
        // 单项 PUT 整份替换 params。删除 stage 也要清空候选首项，避免旧计划恢复它。
        if (entry.at("type") == "Fight" && !params_it->contains("stage")
            && entry.contains("gui") && entry.at("gui").contains("fight")
            && entry.at("gui").at("fight").contains("stage_plan"))
            entry["gui"]["fight"]["stage_plan"][0] = "";
        const tasks::TaskContext task_context { config::doc_client_type(doc),
            config::doc_is_pc_connection(doc) };
        // 单项改参保持严格：未登记类型没有字段表可校验，一律拒绝（unknown_type）。
        tasks::EntryValidation validation = tasks::validate_task_entry(entry, task_context);
        if (!validation.ok) {
            spdlog::warn("PUT /api/tasks/{}/params 参数无效: field={} reason={}", index,
                validation.field, validation.reason);
            return invalid_entry_reply(400, index, validation.field, validation.reason);
        }
        entry = std::move(validation.normalized);
        if (entry.at("type") == "Infrast") {
            if (const auto failure
                = tasks::normalize_infrast_params(entry.at("params"), ctx.infrast_resolver,
                    tasks::infrast_plan_auto(entry))) {
                spdlog::warn("PUT /api/tasks/{}/params 基建方案无效: field={} reason={}", index,
                    failure->field, failure->reason);
                return invalid_entry_reply(400, index, failure->field, failure->reason);
            }
        }
        tasks::LiveParamUpdates updates;
        if (ctx.core_adapter && ctx.core_adapter->running()) {
            if (const auto error = updates.apply_one(*ctx.core_adapter, ctx.task_tracker,
                    index, entry, std::move(old_params), task_context, ctx.infrast_resolver,
                    old_gui ? &*old_gui : nullptr)) {
                return queue_error_reply(*error);
            }
        }
        const config::ApplyResult applied = ctx.config_store.apply_task_queue(current_queue);
        if (!applied.ok) {
            spdlog::warn("任务参数写入失败: {}", applied.error);
            return error_reply(applied.status, applied.code, applied.params);
        }
        const bool live = !updates.commit().empty();
        spdlog::info("任务参数已保存: index={} type={} live={}", index,
            entry.at("type").get<std::string>(), live);
        return json_reply(200,
            nlohmann::json {
                { "index", index },
                { "entry", applied.saved.at(index) },
                { "live", live },
            });
    };
}

} // namespace maaweb::webui::http
