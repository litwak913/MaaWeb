#pragma once

#include "export.h"
#include "options.h"

namespace maaweb::webui {

// 装配 webui daemon 并阻塞直到停机完成（Q10）。
// 返回值即进程退出码：0 = 正常停机（含信号触发），1 = 启动失败（Q13）。
MAAWEB_UI_API int run_daemon(const DaemonOptions& options);

} // namespace maaweb::webui
