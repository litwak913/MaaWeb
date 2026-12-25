#pragma once

#include "export.h"
#include "main/options.h"

#include <string>

namespace maaweb::webui {

// M4 desktop 壳探测/开窗目标（只读解析 CLI > 配置文件 > 默认，不写盘/不生成 token）。
struct ShellTarget {
    bool ok = false;
    std::string error; // ok=false 时的人读原因（entry 写 stderr）

    ListenSpec listen; // 有效监听地址
    std::string token; // 有效 token（配置缺失时可为空）
    std::string probe_host; // 壳连接 daemon 使用的 host（通配地址映射到回环）
    std::string base_url; // http://host:port（无尾斜杠、不含 token）
    std::string window_url; // 交给 webview 的完整 URL（非回环目标附 ?token=）
};

// 只读解析壳目标：配置缺失按默认，主文件损坏按启动同款采纳 .bak，
// 版本不支持/双坏返回 ok=false。不创建/修改任何文件。
MAAWEB_UI_API ShellTarget resolve_shell_target(const DaemonOptions& options);

enum class DaemonProbeKind {
    Running, // 200 且为 MaaWeb status：daemon 已就绪
    Starting, // 503 core_not_ready：MaaWeb daemon 已响应，仍在校验/装载 core
    Absent, // 连接被拒绝/失败：没有 daemon 监听该端口
    Unauthorized, // 401/403：非回环 token 不匹配
    Foreign, // 端口被其他服务占用（HTTP 响应不是 MaaWeb status）
    Failed, // 超时/传输错误等无法判定的失败
};

struct DaemonProbeResult {
    DaemonProbeKind kind = DaemonProbeKind::Failed;
    int status = 0;
    std::string detail;
    std::string webui_version;
    std::string core_mode;
};

// GET /api/status 探测已有 daemon（同步短超时；非回环目标附 Bearer token）。
MAAWEB_UI_API DaemonProbeResult probe_daemon(const ShellTarget& target, int timeout_ms = 1000);

// POST /api/shutdown 通知 daemon 优雅停机。成功（2xx）返回 true；
// 失败返回 false 并写 error（人读原因）。
MAAWEB_UI_API bool request_daemon_shutdown(
    const ShellTarget& target, int timeout_ms = 2000, std::string* error = nullptr);

} // namespace maaweb::webui
