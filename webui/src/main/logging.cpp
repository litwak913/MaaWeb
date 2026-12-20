#include "main/logging.h"

#include <spdlog/sinks/rotating_file_sink.h>
#include <spdlog/sinks/stdout_color_sinks.h>
#include <spdlog/spdlog.h>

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

} // namespace

bool init_logging(const std::filesystem::path& data_dir, LogLevel level)
{
    namespace fs = std::filesystem;

    const fs::path logs_dir = data_dir / "logs";
    std::error_code ec;
    fs::create_directories(logs_dir, ec);
    if (ec) {
        std::fprintf(stderr, "MaaWeb: 无法创建日志目录 \"%s\": %s\n", logs_dir.string().c_str(), ec.message().c_str());
        return false;
    }
    if (!fs::is_directory(logs_dir)) {
        std::fprintf(stderr, "MaaWeb: 日志路径 \"%s\" 不是目录\n", logs_dir.string().c_str());
        return false;
    }

    // Q7：stdout sink（前台人类可读）+ 轮转文件 sink（5MB x 5）
    constexpr std::size_t kMaxSize = 5 * 1024 * 1024;
    constexpr std::size_t kMaxFiles = 5;

    try {
        auto console = std::make_shared<spdlog::sinks::stdout_color_sink_mt>();
        console->set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%^%l%$] [tid %t] %v");

        auto file = std::make_shared<spdlog::sinks::rotating_file_sink_mt>((logs_dir / "maaweb.log").native(), kMaxSize, kMaxFiles);
        file->set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%l] [tid %t] %v");

        auto logger = std::make_shared<spdlog::logger>("maaweb", spdlog::sinks_init_list { console, file });
        logger->set_level(to_spdlog_level(level));
        // error 立即落盘；其余依赖停机时的显式 flush（Q12 停机骨架最后一步）
        logger->flush_on(spdlog::level::err);
        spdlog::set_default_logger(std::move(logger));
        return true;
    } catch (const spdlog::spdlog_ex& e) {
        std::fprintf(stderr, "MaaWeb: 日志初始化失败: %s\n", e.what());
        return false;
    }
}

} // namespace maaweb::webui
