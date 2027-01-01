#include "main/logging.h"

#include "util/path_encoding.h"

#include <spdlog/sinks/rotating_file_sink.h>
#include <spdlog/sinks/stdout_color_sinks.h>
#include <spdlog/spdlog.h>

#include <clocale>
#include <cstdio>
#include <filesystem>

namespace maaweb::webui {

namespace {

    spdlog::level::level_enum to_spdlog_level(LogLevel level)
    {
        switch (level) {
        case LogLevel::Debug:
            return spdlog::level::debug;
        case LogLevel::Info:
            return spdlog::level::info;
        case LogLevel::Warn:
            return spdlog::level::warn;
        case LogLevel::Error:
            return spdlog::level::err;
        }
        return spdlog::level::info;
    }

    void ensure_utf8_c_locale()
    {
#ifdef _WIN32
        // 预编译 spdlog（非 SPDLOG_WCHAR_FILENAMES）经窄 _fsopen 打开文件，CRT 按 LC_CTYPE
        // 代码页解释窄路径；切到 .UTF-8 后配合 path_to_utf8 支持完整 UTF-16 路径。
        std::setlocale(LC_CTYPE, ".UTF-8");
#endif
    }

} // namespace

bool init_logging(const std::filesystem::path& data_dir, LogLevel level)
{
    namespace fs = std::filesystem;
    ensure_utf8_c_locale();

    const fs::path logs_dir = data_dir / "logs";
    const std::string log_file = util::path_to_utf8(logs_dir / "maaweb.log");
    std::error_code ec;
    fs::create_directories(logs_dir, ec);
    if (ec) {
        std::fprintf(stderr, "MaaWeb: 无法创建日志目录 \"%s\": %s\n",
            util::path_to_utf8(logs_dir).c_str(), ec.message().c_str());
        return false;
    }
    if (!fs::is_directory(logs_dir, ec)) {
        std::fprintf(stderr, "MaaWeb: 日志路径 \"%s\" 不是目录\n", util::path_to_utf8(logs_dir).c_str());
        return false;
    }

    // stdout sink（前台人类可读）+ 轮转文件 sink（5MB x 5）
    constexpr std::size_t kMaxSize = std::size_t { 5 } * 1024 * 1024;
    constexpr std::size_t kMaxFiles = 5;

    const auto log_level = to_spdlog_level(level);
    try {
        auto console = std::make_shared<spdlog::sinks::stdout_color_sink_mt>();
        console->set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%^%l%$] [tid %t] %v");

        auto file = std::make_shared<spdlog::sinks::rotating_file_sink_mt>(log_file, kMaxSize, kMaxFiles);
        file->set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%l] [tid %t] %v");

        auto logger = std::make_shared<spdlog::logger>("maaweb", spdlog::sinks_init_list { console, file });
        logger->set_level(log_level);
        // error 立即落盘；其余依赖停机时的显式 flush
        logger->flush_on(spdlog::level::err);
        spdlog::set_default_logger(std::move(logger));
    } catch (const std::exception& e) {
        std::fprintf(stderr, "MaaWeb: 日志初始化失败: %s\n", e.what());
        return false;
    }

    spdlog::info("日志系统初始化完成: level={} file={}", spdlog::level::to_string_view(log_level),
        log_file);
    return true;
}

std::shared_ptr<spdlog::logger> init_events_log(const std::filesystem::path& data_dir)
{
    namespace fs = std::filesystem;
    ensure_utf8_c_locale();

    const fs::path debug_dir = data_dir / "debug";
    std::error_code ec;
    fs::create_directories(debug_dir, ec);
    if (ec || !fs::is_directory(debug_dir, ec)) {
        spdlog::warn("无法创建事件日志目录 \"{}\": {}（事件落盘降级关闭）", util::path_to_utf8(debug_dir),
            ec.message());
        return nullptr;
    }

    // 与主 logger 同款轮转参数；pattern 仅 %v：文件即纯 JSONL 流
    constexpr std::size_t kMaxSize = std::size_t { 5 } * 1024 * 1024;
    constexpr std::size_t kMaxFiles = 5;

    try {
        auto file = std::make_shared<spdlog::sinks::rotating_file_sink_mt>(
            util::path_to_utf8(debug_dir / "events.log"), kMaxSize, kMaxFiles);
        file->set_pattern("%v");

        auto logger = std::make_shared<spdlog::logger>("events", std::move(file));
        // 事件流不受 --log-level 过滤（心跳按 info 走，落盘是数据流不是诊断日志）
        logger->set_level(spdlog::level::debug);
        // 每条落盘即 flush：events.log 可 tail -f 观察，且崩溃不丢尾巴
        logger->flush_on(spdlog::level::info);

        spdlog::register_logger(logger); // 停机时随 spdlog::shutdown() 一并 flush
        return logger;
    } catch (const std::exception& e) {
        spdlog::warn("事件日志初始化失败: {}（事件落盘降级关闭）", e.what());
        return nullptr;
    }
}

} // namespace maaweb::webui
