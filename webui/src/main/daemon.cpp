#include "main/daemon.h"

#include "app/daemon_app.h"
#include "main/logging.h"
#include "main/signals.h"

#include <spdlog/spdlog.h>

#include <cstdio>
#include <filesystem>
#include <string_view>

#if defined(_WIN32)
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace maaweb::webui {

namespace {

    // Q6：数据根目录 = 可执行文件同目录（core 装载约定同款；daemon 将来被壳后台
    // spawn 时 cwd 不可控，不能依赖工作目录）。失败返回空路径。
    std::filesystem::path exe_path()
    {
#if defined(_WIN32)
        wchar_t buffer[MAX_PATH] = { };
        const DWORD length = ::GetModuleFileNameW(nullptr, buffer, MAX_PATH);
        if (length == 0 || length >= MAX_PATH)
            return { };
        return std::filesystem::path { std::wstring_view { buffer, length } };
#else
        std::string buffer(4096, '\0');
        const auto length = ::readlink("/proc/self/exe", buffer.data(), buffer.size() - 1);
        if (length <= 0)
            return { };
        buffer.resize(static_cast<std::size_t>(length));
        return std::filesystem::path { buffer };
#endif
    }

} // namespace

int run_daemon(const DaemonOptions& options)
{
    const std::filesystem::path data_dir = exe_path().parent_path();
    if (data_dir.empty()) {
        std::fputs("MaaWeb: 无法定位可执行文件路径，退出\n", stderr);
        return 1;
    }

    if (!init_logging(data_dir, options.log_level)) {
        return 1; // init_logging 已向 stderr 输出结构化原因（Q13：启动失败）
    }

    ShutdownSignal shutdown;
    if (!install_shutdown_handler(shutdown)) {
        spdlog::error("停机信号处理器注册失败");
        spdlog::shutdown();
        return 1;
    }

    // ---- 装配收口（001）：daemon_app 为组合根 / 运行时所有者 ----
    app::DaemonApp daemon { data_dir, options };
    if (!daemon.start()) {
        spdlog::default_logger()->flush();
        spdlog::shutdown();
        return 1;
    }

    spdlog::info("daemon 就绪，等待停机请求");
    shutdown.wait();
    spdlog::info("收到停机请求，开始优雅停机");

    daemon.stop();

    spdlog::info("MaaWeb daemon 已停止");
    spdlog::default_logger()->flush();
    spdlog::shutdown();
    return 0;
}

} // namespace maaweb::webui
