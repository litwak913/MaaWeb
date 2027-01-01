#include "main/daemon.h"

#include "app/daemon_app.h"
#include "crash/crash_handler.h"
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

    const std::filesystem::path crash_log = data_dir / "logs" / "maaweb.log";
    if (!maaweb::crash::install_handler(crash_log.native().c_str())) {
        spdlog::warn("崩溃信号处理器注册失败；崩溃时可能无法写入主日志");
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

    // MaaCore 装载时会注册自己的 SIGSEGV/SIGABRT/SIGFPE/SIGILL 处理器；
    // core 就绪后再次安装，确保崩溃信息写入 MaaWeb 主日志。
    if (!maaweb::crash::install_handler(crash_log.native().c_str())) {
        spdlog::warn("崩溃信号处理器覆盖 core 处理器失败");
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
