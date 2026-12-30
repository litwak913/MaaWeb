#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace maaweb::webui::util {

// 路径与 UTF-8 之间的显式转换，不依赖 CRT locale 或系统 ANSI 代码页。
// Windows 上 path::string() / path(std::string) 走 CP_ACP：跨编码边界混用会产生
// GBK/UTF-8 乱码，且路径含 CP_ACP 无法表示的字符时抛 std::filesystem_error。
inline std::string path_to_utf8(const std::filesystem::path& path)
{
#ifdef _WIN32
    const auto u8 = path.u8string();
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
#else
    return path.string();
#endif
}

inline std::filesystem::path utf8_to_path(std::string_view text)
{
#ifdef _WIN32
    return std::filesystem::path(
        std::u8string_view(reinterpret_cast<const char8_t*>(text.data()), text.size()));
#else
    return std::filesystem::path(text);
#endif
}

} // namespace maaweb::webui::util
