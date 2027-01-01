#pragma once

#include "app/daemon_context.h"
#include "http/http_server.h"
#include "main/options.h"

#include <string_view>

namespace maaweb::webui::resources {
class RecruitTagCatalog;
class OperatorCatalog;
class ItemCatalog;
class StageCatalog;
class InfrastPlanStore;
}

namespace maaweb::webui::http {

// 将各组 REST 端点安装到 HttpServerConfig。http 层只消费字符串钩子，
// 这些函数负责 JSON 解析、调用应用操作与错误码映射。
void bind_config_api(HttpServerConfig& config, app::DaemonContext ctx,
    const DaemonOptions& options);

void bind_tasks_api(HttpServerConfig& config, app::DaemonContext ctx);

void bind_control_api(HttpServerConfig& config, app::DaemonContext ctx);

void bind_copilot_api(HttpServerConfig& config, const app::DaemonContext& ctx,
    const std::filesystem::path& data_dir);

// 仅供后端构造的单次任务使用，调用前不持有 runtime_mutex。
ApiReply start_tool(app::DaemonContext ctx, std::string_view type, nlohmann::json params);

void bind_resources_api(HttpServerConfig& config, resources::RecruitTagCatalog& tags,
    resources::OperatorCatalog& operators, resources::ItemCatalog& items,
    resources::StageCatalog& stages, resources::InfrastPlanStore& infrast_plans);

void bind_recognition_api(HttpServerConfig& config, app::DaemonContext ctx,
    const std::filesystem::path& data_dir);

} // namespace maaweb::webui::http
