#pragma once

#include <filesystem>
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

    // config 三层合并 / restart 提示的有效值比较（Q15）
    bool operator==(const ListenSpec&) const = default;
};

// 三层优先级的兜底层：显式 CLI > 配置文件 > 此默认（M1 配置条目已落地，Q2）
inline constexpr ListenSpec kDefaultListen { "127.0.0.1", 9527 };

// daemon 装配参数。entry 解析 CLI 后组装，webui 不接触 argc/argv（Q1）。
struct DaemonOptions {
    // CLI 显式给出 --listen 时才有值（Q4：区分"显式"与"落默认"）
    std::optional<ListenSpec> listen;

    // --core-dir：M1 仅解析存入，MaaCoreAdapter 落地（M2）后生效（Q5）
    std::optional<std::string> core_dir;

    // --skip-core：同上，M2 生效（Q5）
    bool skip_core = false;

    // --token：三层优先级最高层（CLI > maaweb.json > 首启自动生成，Q3）；空 = 未提供
    std::string token;

    // --config：显式配置文件路径（Q2c）；缺省 = <exe>/config/maaweb.json
    std::optional<std::filesystem::path> config_path;

    LogLevel log_level = LogLevel::Info;
};

} // namespace maaweb::webui
