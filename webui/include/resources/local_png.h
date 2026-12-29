#pragma once

#include <filesystem>
#include <fstream>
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
    std::error_code ec;
    const auto size = std::filesystem::file_size(path, ec);
    constexpr std::string_view signature = "\x89PNG\r\n\x1a\n";
    if (ec || size <= signature.size() || size > 4 * 1024 * 1024) {
        return std::nullopt;
    }
    std::ifstream in(path, std::ios::binary);
    std::string bytes(size, '\0');
    if (!in.read(bytes.data(), static_cast<std::streamsize>(size)) || !bytes.starts_with(signature)) {
        return std::nullopt;
    }
    return bytes;
}

} // namespace maaweb::webui::resources
