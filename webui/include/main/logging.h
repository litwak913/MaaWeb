#pragma once

#include "options.h"

#include <filesystem>

namespace maaweb::webui {

// 初始化全局默认 logger：stdout + 轮转文件双 sink（Q7、Q15）。
// logs/ 挂在 data_dir 之下（Q6：数据根目录 = 可执行文件同目录）。
// 失败时向 stderr 输出结构化原因并返回 false（Q13：启动失败 = 退出码 1）。
bool init_logging(const std::filesystem::path& data_dir, LogLevel level);

} // namespace maaweb::webui
