#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace maaweb::webui::core {

// 只生成 CoreLoadResult.detail 中的装载诊断。系统错误由调用方在装载失败时立即取回。
std::string windows_load_error(std::uint32_t code, std::string_view system_message);
std::string posix_load_error(std::string_view dlerror_message);

} // namespace maaweb::webui::core
