#pragma once

#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>

namespace maaweb::webui::copilot {

inline constexpr std::size_t kMaxBytes = std::size_t { 1024 } * 1024;

struct Job {
    std::filesystem::path path;
    std::string stage_name;
    std::string task_type;
};

struct Result {
    Job job;
    std::string error;
    std::string field;
    std::string reason;

    bool ok() const { return error.empty(); }
};

// 原始文件名只参与校验，路径始终由 daemon 分配。
Result upload(const std::filesystem::path& data_dir, std::string_view filename,
    std::string_view content);
Result load(const std::filesystem::path& data_dir, std::string_view filename);

} // namespace maaweb::webui::copilot
