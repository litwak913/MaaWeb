#include "http/http_api.h"

#include "config/config_store.h"
#include "http/http_reply.h"
#include "schedule/records.h"
#include "tasks/queue_control.h"

#include <spdlog/spdlog.h>

#include <mutex>
#include <utility>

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
        nlohmann::json parsed
            = nlohmann::json::parse(body, nullptr, /*allow_exceptions=*/false);
        if (parsed.is_discarded()) {
            spdlog::warn("PUT /api/config 请求体不是合法 JSON");
            return error_reply(400, "invalid_json");
        }
        const tasks::ConfigUpdate update(std::move(parsed), ctx.infrast_resolver);
        if (const auto& validation = update.validation(); !validation.ok) {
            spdlog::warn("PUT /api/config 配置校验失败: code={} detail={}", validation.code,
                validation.error);
            return error_reply(validation.status, validation.code, validation.params);
        }
        const bool pending = ctx.start_coordinator.pending();
        const bool active = ctx.core_adapter && ctx.core_adapter->running();
        const auto before = ctx.config_store.snapshot_for_update(pending || active);
        if (pending) {
            nlohmann::json current_queue;
            if (const auto error = tasks::normalized_current_queue(before, current_queue))
                return queue_error_reply(*error);
            schedule::clear_task_records(current_queue);
            if (update.queue() != current_queue)
                return error_reply(409, "task_running");
        }
        const std::string before_client_type = config::doc_client_type(before);
        const auto& after_client_type = update.context().client_type;
        if (before_client_type != after_client_type) {
            if (active || pending) {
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
        // 自动连接期间已要求队列完全相同。运行中仅允许结构不变的热更新。
        tasks::LiveParamUpdates updates;
        if (active && !pending) {
            if (const auto error = updates.apply_changes(*ctx.core_adapter, ctx.task_tracker,
                    before, update.queue(), update.context(), ctx.infrast_resolver)) {
                return queue_error_reply(*error);
            }
        }
        const config::ApplyResult applied = update.apply(ctx.config_store);
        if (!applied.ok) {
            // 校验已过，此处仅剩写盘失败；人读详情只进日志，wire 返回稳定 code + params
            spdlog::warn("配置写入失败: {}", applied.error);
            return error_reply(applied.status, applied.code, applied.params);
        }
        const auto live_indices = updates.commit();
        const config::RestartHint hint = config::restart_hint(running, before, applied.saved);
        nlohmann::json response = {
            { "config", applied.saved },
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
