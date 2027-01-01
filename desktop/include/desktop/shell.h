#pragma once

#include "export.h"

#include <functional>
#include <string>

namespace maaweb::desktop {

// 主窗口装配参数。URL 由调用方给出完整地址，desktop 不读取配置、不拼 token。
struct TrayState {
    bool can_start = false;
    bool can_stop = false;
    std::string start_error;
    std::string stop_error;
};

struct ShellOptions {
    std::string url;
    std::string title = "MaaWeb";
    int width = 1280;
    int height = 800;
    bool close_to_tray = false;
    std::function<TrayState()> tray_state;
    std::function<void(bool start)> control;
};

// 在当前（主）线程创建并运行主窗口，阻塞至窗口关闭。
// 返回 0 表示正常关闭，1 表示参数校验或 WebView 创建/运行失败（错误写 stderr）。
MAAWEB_DESKTOP_API int run_shell(const ShellOptions& options);

} // namespace maaweb::desktop
