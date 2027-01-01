#include "main/daemon.h"

#include "app/daemon_app.h"
#include "main/logging.h"
#include "main/paths.h"
#include "main/signals.h"
#include "util/console_encoding.h"

#include <spdlog/spdlog.h>

#include <cstdio>
#include <filesystem>

namespace maaweb::webui {

int run_daemon(const DaemonOptions& options)
{
    util::ConsoleUtf8Scope console_utf8;
    // 数据根目录 = 可执行文件同目录（core 装载约定同款；daemon 被壳后台
    // spawn 时 cwd 不可控，不能依赖工作目录）。
    const std::filesystem::path data_dir = executable_path().parent_path();
    if (data_dir.empty()) {
        std::fputs("MaaWeb: 无法定位可执行文件路径，退出\n", stderr);
        return 1;
    }

    if (!init_logging(data_dir, options.log_level)) {
        return 1; // init_logging 已向 stderr 输出结构化原因（启动失败）
    }

    ShutdownSignal shutdown;
    if (!install_shutdown_handler(shutdown)) {
        spdlog::error("停机信号处理器注册失败");
        spdlog::shutdown();
        return 1;
    }

    // DaemonApp 负责装配并持有运行时组件。
    // POST /api/shutdown 与信号处理共用同一优雅停机入口。
    app::DaemonApp daemon { data_dir, options, [&shutdown] { shutdown.request(); } };
    if (!daemon.start()) {
        spdlog::default_logger()->flush();
        spdlog::shutdown();
        return 1;
    }

    spdlog::info("daemon 就绪，等待停机请求");
    shutdown.wait();
    spdlog::info("收到停机请求（来源：{}），开始优雅停机", shutdown.trigger_description());

    daemon.stop();

    spdlog::info("MaaWeb daemon 已停止");
    spdlog::default_logger()->flush();
    spdlog::shutdown();
    return 0;
}

} // namespace maaweb::webui
