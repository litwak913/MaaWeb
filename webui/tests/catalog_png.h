#pragma once

#include "test_util.h"

#ifdef _WIN32
#include <windows.h>
#endif

namespace maaweb::test {

using std::literals::operator""sv;

// 1×1 灰度 PNG，普通文件和符号链接目标使用完全相同的字节。
inline constexpr auto kTestPng =
    "\x89PNG\r\n\x1a\n"
    "\x00\x00\x00\x0dIHDR\x00\x00\x00\x01\x00\x00\x00\x01\x08\x00\x00\x00\x00\x3a\x7e\x9b\x55"
    "\x00\x00\x00\x0aIDAT\x78\x9c\x63\xf8\x0f\x00\x01\x01\x01\x00\xb1\x38\xf6\x14"
    "\x00\x00\x00\x00IEND\xae\x42\x60\x82"sv;

inline bool create_png_symlink(const std::filesystem::path& target, const std::filesystem::path& link)
{
    std::error_code ec;
    // TMPDIR 可能是相对路径，链接中的相对目标则从链接所在目录解析。
    std::filesystem::create_symlink(std::filesystem::absolute(target), link, ec);
    if (ec == std::errc::permission_denied || ec == std::errc::operation_not_permitted
        || ec == std::errc::operation_not_supported
#ifdef _WIN32
        || ec == std::error_code(ERROR_PRIVILEGE_NOT_HELD, std::system_category())
#endif
    ) {
        MESSAGE("跳过 ", link.filename().string(), " 的符号链接拒读检查，无法建链：", ec.message());
        return false;
    }
    REQUIRE_MESSAGE(!ec, ec.message());
    REQUIRE(std::filesystem::is_symlink(link));
    REQUIRE(read_text(link) == kTestPng);
    return true;
}

} // namespace maaweb::test
