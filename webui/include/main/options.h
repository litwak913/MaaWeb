#pragma once

#include <optional>
#include <string>

namespace maaweb::webui {

// --log-level 取值（CLI 字符串在 entry 侧映射，Q8）
enum class LogLevel {
    Debug,
    Info,
    Warn,
    Error,
};

struct ListenSpec {
    std::string host;
    int port = 0;
};

// 进程内置默认（Q4 三层优先级的兜底层：显式 CLI > 配置文件 > 此默认；
// M1 配置条目落地前，中间层悬空）
inline constexpr ListenSpec kDefaultListen { "127.0.0.1", 9527 };

// daemon 装配参数。entry 解析 CLI 后组装，webui 不接触 argc/argv（Q1）。
struct DaemonOptions {
    // CLI 显式给出 --listen 时才有值（Q4：区分"显式"与"落默认"）
    std::optional<ListenSpec> listen;

    // --core-dir：M1 仅解析存入，MaaCoreAdapter 落地（M2）后生效（Q5）
    std::optional<std::string> core_dir;

    // --skip-core：同上，M2 生效（Q5）
    bool skip_core = false;

    // --token（Q5a）：非回环监听时的访问凭据；空 = 未提供。
    // 配置条目落地后并入 Q4 三层优先级（CLI 仍为最高层）。
    std::string token;

    LogLevel log_level = LogLevel::Info;
};

} // namespace maaweb::webui
