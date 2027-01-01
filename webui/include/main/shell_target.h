#pragma once

#include "export.h"
#include "main/options.h"

#include <stop_token>
#include <string>

namespace maaweb::webui {

// desktop 壳探测/开窗目标（只读解析 CLI > 配置文件 > 默认，不写盘/不生成 token）。
struct ShellTarget {
    bool ok = false;
    std::string error; // ok=false 时的人读原因（entry 写 stderr）

    bool close_to_tray = false;
    ListenSpec listen; // 有效监听地址
    std::string token; // 有效 token（配置缺失时可为空）
    std::string probe_host; // 壳连接 daemon 使用的 host（通配地址映射到回环）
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

enum class QueueState {
    Unknown,
    Idle,
    Active,
};

struct DaemonProbeResult {
    QueueState queue = QueueState::Unknown;
    std::string pid;
    bool matches_child(unsigned long child) const
    {
        return child && (kind == DaemonProbeKind::Running || kind == DaemonProbeKind::Starting)
            && pid == std::to_string(child);
    }
    DaemonProbeKind kind = DaemonProbeKind::Failed;
    std::string detail;
};

// GET /api/status 探测已有 daemon（同步短超时；非回环目标附 Bearer token）。
MAAWEB_UI_API DaemonProbeResult probe_daemon(const ShellTarget& target, int timeout_ms = 1000, const std::stop_token& stop = { });

// 返回空串表示已受理，否则返回供菜单翻译的错误键。
MAAWEB_UI_API std::string request_daemon_start(const ShellTarget&, const std::stop_token& = { });
MAAWEB_UI_API std::string request_daemon_stop(const ShellTarget&, const std::stop_token& = { });

// POST /api/shutdown 通知 daemon 优雅停机。成功（2xx）返回 true；
// 失败返回 false 并写 error（人读原因）。
MAAWEB_UI_API bool request_daemon_shutdown(
    const ShellTarget& target, int timeout_ms = 2000, std::string* error = nullptr, unsigned long expected_pid = 0);

} // namespace maaweb::webui
