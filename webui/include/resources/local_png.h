#pragma once

#include "util/file_io.h"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace maaweb::webui::resources {

inline bool is_png_file(const std::filesystem::path& path)
{
    std::error_code ec;
    return std::filesystem::is_regular_file(std::filesystem::symlink_status(path, ec));
}

// 调用方仅传入目录收录的 ID 构成的路径。
inline std::optional<std::string> read_local_png(const std::filesystem::path& path)
{
    if (!is_png_file(path)) {
        return std::nullopt;
    }
    constexpr std::string_view signature = "\x89PNG\r\n\x1a\n";
    constexpr std::uintmax_t kMaxPngBytes = std::uintmax_t { 4 } * 1024 * 1024;
    auto bytes = util::read_file_bytes(path, kMaxPngBytes);
    if (!bytes || bytes->size() <= signature.size() || !bytes->starts_with(signature)) {
        return std::nullopt;
    }
    return bytes;
}

} // namespace maaweb::webui::resources
