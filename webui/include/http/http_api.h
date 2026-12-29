#pragma once

#include "app/daemon_context.h"
#include "http/http_server.h"
#include "main/options.h"

namespace maaweb::webui {
namespace resources {
    class RecruitTagCatalog;
}
} // namespace maaweb::webui

namespace maaweb::webui::http {

// 将各组 REST 端点安装到 HttpServerConfig。http 层只消费字符串钩子，
// 这些函数负责 JSON 解析、调用应用操作与错误码映射。
void bind_config_api(HttpServerConfig& config, const app::DaemonContext& ctx,
    const DaemonOptions& options);

void bind_tasks_api(HttpServerConfig& config, const app::DaemonContext& ctx);

void bind_control_api(HttpServerConfig& config, const app::DaemonContext& ctx);

void bind_resources_api(HttpServerConfig& config, resources::RecruitTagCatalog& catalog);

} // namespace maaweb::webui::http
