#pragma once

#include <filesystem>
#include <optional>
#include <string>

namespace maaweb::webui {

// --log-level 取值（CLI 字符串在 entry 侧映射）
enum class LogLevel {
    Debug,
    Info,
    Warn,
    Error,
};

struct ListenSpec {
    std::string host;
    int port = 0;

    // config 三层合并 / restart 提示的有效值比较
    bool operator==(const ListenSpec&) const = default;
};

// 三层优先级的兜底层：显式 CLI > 配置文件 > 此默认。
// 按值返回避免全局 std::string 的静态初始化在 main 之前抛异常。
inline ListenSpec default_listen()
{
    return { "127.0.0.1", 9527 };
}

// daemon 装配参数。entry 解析 CLI 后组装，webui 不接触 argc/argv。
struct DaemonOptions {
    // CLI 显式给出 --listen 时才有值
    std::optional<ListenSpec> listen;

    // --core-dir：指定后只探测此目录；未跳过装载时，探测或装载失败即拒启。
    std::optional<std::filesystem::path> core_dir;

    // --skip-core：保留目录探测供只读资源接口使用，跳过 Native 装载并使用 Stub。
    bool skip_core = false;

    // --token：三层优先级最高层（CLI > maaweb.json > 首启自动生成）；空 = 未提供
    std::string token;

    // --config：显式配置文件路径；缺省 = <exe>/config/maaweb.json
    std::optional<std::filesystem::path> config_path;

    LogLevel log_level = LogLevel::Info;
};

} // namespace maaweb::webui
