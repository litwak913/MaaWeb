#include "http/http_api.h"

#include "config/config_store.h"
#include "http/http_reply.h"
#include "tasks/queue_control.h"
#include "tasks/task_queue.h"

#include <spdlog/spdlog.h>

#include <mutex>

namespace maaweb::webui::http {

void bind_config_api(HttpServerConfig& config, app::DaemonContext ctx,
    const DaemonOptions& options)
{
    // 上下文只含引用，按值捕获即可安全覆盖组件生命周期（Impl 不移动）。
    config.get_config = [ctx] {
        return json_reply(200, ctx.config_store.document());
    };
    const config::RestartBaseline running {
        config.listen, config.token, options.listen.has_value(), !options.token.empty()
    };
    config.put_config = [ctx, running](const std::string& body) -> ApiReply {
        std::lock_guard lock(ctx.runtime_mutex);
        // 外层包装（"config" 键）：避免 restart 提示混入文档、经"GET→PUT 回传"
        // 被未知字段透传策略持久化
        const nlohmann::json before = ctx.config_store.document();
        nlohmann::json parsed
            = nlohmann::json::parse(body, nullptr, /*allow_exceptions=*/false);
        if (parsed.is_discarded()) {
            spdlog::warn("PUT /api/config 请求体不是合法 JSON");
            return error_reply(400, "invalid_json");
        }
        // 完整纯校验先于一切断连/热更新副作用：校验失败严格无副作用（C9）
        if (const config::ApplyResult validation = config::validate_config(parsed);
            !validation.ok) {
            spdlog::warn("PUT /api/config 配置校验失败: code={} detail={}", validation.code,
                validation.error);
            return error_reply(validation.status, validation.code, validation.params);
        }
        // validate_config 已保证 task_queue 合法；此处取规范化结果供运行中比对与落盘
        const tasks::TaskContext task_context { config::doc_client_type(parsed),
            config::doc_is_pc_connection(parsed) };
        const auto task_queue = parsed.find("task_queue");
        if (task_queue != parsed.end()) {
            *task_queue = tasks::validate_task_queue(*task_queue, task_context,
                tasks::UnknownTaskType::Preserve)
                              .normalized;
            // 自定义基建方案：旧绝对路径改写为逻辑 ID，越界或越权路径拒绝落盘。
            if (const auto failure
                = tasks::normalize_infrast_queue(*task_queue, ctx.infrast_resolver)) {
                spdlog::warn("PUT /api/config 基建方案无效: index={} field={} reason={}",
                    failure->index, failure->failure.field, failure->failure.reason);
                return invalid_entry_reply(400, failure->index, failure->failure.field,
                    failure->failure.reason);
            }
        }
        if (ctx.start_coordinator.pending()) {
            nlohmann::json current_queue;
            if (const auto error = tasks::normalized_current_queue(before, current_queue))
                return queue_error_reply(*error);
            const auto empty_queue = nlohmann::json::array();
            const auto& incoming = task_queue == parsed.end() ? empty_queue : *task_queue;
            if (incoming != current_queue)
                return error_reply(409, "task_running");
        }
        const std::string before_client_type = config::doc_client_type(before);
        const std::string after_client_type = config::doc_client_type(parsed);
        if (before_client_type != after_client_type) {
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
        tasks::LiveParamUpdates updates;
        if (ctx.core_adapter && ctx.core_adapter->running()) {
            const auto empty_queue = nlohmann::json::array();
            const auto& incoming = task_queue == parsed.end() ? empty_queue : *task_queue;
            const tasks::TaskContext live_context { after_client_type,
                config::doc_is_pc_connection(parsed) };
            if (const auto error = updates.apply_changes(*ctx.core_adapter, ctx.task_tracker,
                    before, incoming, live_context, ctx.infrast_resolver)) {
                return queue_error_reply(*error);
            }
        }
        const config::ApplyResult applied = ctx.config_store.apply(parsed);
        if (!applied.ok) {
            // 校验已过，此处仅剩写盘失败；人读详情只进日志，wire 返回稳定 code + params
            spdlog::warn("配置写入失败: {}", applied.error);
            return error_reply(applied.status, applied.code, applied.params);
        }
        const auto live_indices = updates.commit();
        const config::RestartHint hint = config::restart_hint(running, before, parsed);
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
