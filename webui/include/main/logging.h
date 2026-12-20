#pragma once

#include "options.h"

#include <filesystem>
#include <memory>

namespace spdlog {
class logger;
}

namespace maaweb::webui {

// 初始化全局默认 logger：stdout + 轮转文件双 sink（Q7、Q15）。
// logs/ 挂在 data_dir 之下（Q6：数据根目录 = 可执行文件同目录）。
// 失败时向 stderr 输出结构化原因并返回 false（Q13：启动失败 = 退出码 1）。
bool init_logging(const std::filesystem::path& data_dir, LogLevel level);

// 事件总线专用结构化落盘 logger（001 事件流：debug/events.log，一行一 JSON 帧，
// pattern 仅 %v 保持纯 JSONL）。创建失败返回 nullptr——事件落盘属辅助通道，
// 降级为仅广播不拒启（Q13 对比：主 logger 失败才拒启）。
// 成功后注册为具名 logger "events"，停机时随 spdlog::shutdown() 一并 flush。
std::shared_ptr<spdlog::logger> init_events_log(const std::filesystem::path& data_dir);

} // namespace maaweb::webui
