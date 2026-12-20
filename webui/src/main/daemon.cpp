#include "main/daemon.h"

#include "main/logging.h"
#include "main/signals.h"
#include "main/version.h"

#include <spdlog/spdlog.h>

#include <cstdio>
#include <filesystem>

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

    // ---- 启动日志四要素：版本 / 生效 listen / 数据根目录 / core 状态 ----
    // Q4 三层优先级：显式 CLI > 配置文件 > 内置默认；M1 配置层暂缺，此处理解为两层。
    const ListenSpec listen = options.listen.value_or(kDefaultListen);
    spdlog::info("MaaWeb daemon v{} 启动", kWebUiVersion);
    spdlog::info("生效监听地址: {}:{} （来源: {}）", listen.host, listen.port,
        options.listen.has_value() ? "命令行" : "内置默认");
    spdlog::info("数据根目录: {}", data_dir.string());

    if (options.skip_core) {
        spdlog::info("core 装载: --skip-core 已指定（MaaCoreAdapter 于 M2 落地）");
    } else {
        spdlog::info("core 装载: MaaCoreAdapter 于 M2 落地");
    }
    // Q5：M1 仅解析存入；验收要求提示行只在 debug 级别出现
    if (options.core_dir) {
        spdlog::debug("core-dir=\"{}\": core 装载条目（M2）落地后生效", *options.core_dir);
    }
    if (options.skip_core) {
        spdlog::debug("--skip-core: core 装载条目（M2）落地后生效");
    }

    ShutdownSignal shutdown;
    if (!install_shutdown_handler(shutdown)) {
        spdlog::error("停机信号处理器注册失败");
        spdlog::shutdown();
        return 1;
    }

    // ---- 停机顺序骨架（Q12）：对外服务 -> 内部组件 -> 日志 ----
    spdlog::info("daemon 就绪，等待停机请求");
    shutdown.wait();
    spdlog::info("收到停机请求，开始优雅停机");

    // [插槽 1] http stop：M1 "cpp-httplib 装配"条目落地时在此插入
    // [插槽 2] bus drain：M1 "事件总线"条目落地时在此插入

    spdlog::info("MaaWeb daemon 已停止");
    spdlog::default_logger()->flush();
    spdlog::shutdown();
    return 0;
}

} // namespace maaweb::webui
