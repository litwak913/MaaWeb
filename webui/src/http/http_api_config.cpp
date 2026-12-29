#include "http/http_api.h"

#include "config/config_store.h"
#include "http/http_reply.h"
#include "tasks/queue_control.h"
#include "tasks/task_queue.h"

#include <spdlog/spdlog.h>

#include <mutex>
#include <utility>
#include <vector>

namespace maaweb::webui::http {

void bind_config_api(HttpServerConfig& config, const app::DaemonContext& ctx,
    const DaemonOptions& options)
{
    // 上下文只含引用，按值捕获即可安全覆盖组件生命周期（Impl 不移动）。
    config.get_config = [ctx] {
        return ctx.config_store.document().dump();
    };
    config.put_config = [ctx, options](const std::string& body) -> ConfigReply {
        std::lock_guard lock(ctx.runtime_mutex);
        // 外层包装（"config" 键）：避免 restart 提示混入文档、经"GET→PUT 回传"
        // 被未知字段透传策略持久化（Q12/Q7 联动裁决）
        const nlohmann::json before = ctx.config_store.document();
        nlohmann::json parsed
            = nlohmann::json::parse(body, nullptr, /*allow_exceptions=*/false);
        if (parsed.is_discarded()) {
            spdlog::warn("PUT /api/config 请求体不是合法 JSON");
            return error_reply(400, "invalid_json");
        }
        if (const config::ApplyResult game_check = config::validate_game_block(parsed);
            !game_check.ok) {
            spdlog::warn("PUT /api/config game 设置无效: {}", game_check.error);
            return error_reply(game_check.status, game_check.code, game_check.params);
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
                parsed["task_queue"] = parsed_task_queue;
            }
        }
        const std::string before_client_type = config::doc_client_type(before);
        const std::string after_client_type = config::doc_client_type(parsed);
        if (parsed.is_object() && before_client_type != after_client_type) {
            if (ctx.core_adapter
                && (ctx.core_adapter->running() || ctx.start_coordinator.pending())) {
                spdlog::warn("PUT /api/config 拒绝：任务运行中或自动连接启动中不可切换客户端类型 "
                             "({} -> {})",
                    before_client_type, after_client_type);
                return error_reply(409, "client_type_locked");
            }
            if (ctx.core_adapter && ctx.core_adapter->connected()) {
                if (!ctx.core_adapter->disconnect()) {
                    spdlog::warn("PUT /api/config 切换客户端类型时断开旧连接失败");
                    return error_reply(502, "disconnect_failed");
                }
                ctx.task_tracker.reset(); // 重建实例 TaskId 重新计数，清旧映射防碰撞
                spdlog::info("全局客户端类型切换（{} -> {}），已断开当前空闲连接；"
                             "下次连接/启动按新客户端生效",
                    before_client_type, after_client_type);
            }
        }
        // 运行中：task_queue 结构变化一律拒绝（与 WPF 相似）；仅 params 变化走热更新
        // （缺席 task_queue 等价空队列，结构变化同样拒绝）。
        std::vector<std::size_t> live_indices;
        if (parsed.is_object() && ctx.core_adapter && ctx.core_adapter->running()) {
            nlohmann::json current_queue;
            if (const auto queue_error
                = tasks::normalized_current_queue(ctx.config_store, current_queue)) {
                return queue_error_reply(500, *queue_error);
            }
            const nlohmann::json incoming_queue
                = task_queue_present ? parsed_task_queue : nlohmann::json::array();
            if (!tasks::same_queue_structure(current_queue, incoming_queue)) {
                spdlog::warn("PUT /api/config 拒绝：运行中任务队列结构不可变");
                return error_reply(409, "task_structure_locked");
            }
            if (const auto live_error = tasks::apply_live_param_changes(
                    ctx.core_adapter.get(), ctx.task_tracker, current_queue, incoming_queue,
                    live_indices, after_client_type)) {
                return queue_error_reply(409, *live_error);
            }
        }
        const config::ApplyResult applied = ctx.config_store.apply(parsed);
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
}

} // namespace maaweb::webui::http
