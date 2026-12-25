#pragma once

#include "export.h"

#include <filesystem>

namespace maaweb::webui {

// 当前可执行文件完整路径（不依赖 argv[0] / cwd）。
// Linux: /proc/self/exe；Windows: GetModuleFileNameW；macOS: _NSGetExecutablePath。
// 失败返回空路径。
MAAWEB_UI_API std::filesystem::path executable_path();

} // namespace maaweb::webui
