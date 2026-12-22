#pragma once

#include "config/config_store.h"
#include "core/core_paths.h"
#include "http/http_server.h"
#include "main/options.h"

#include <filesystem>
#include <memory>
#include <optional>
#include <string>

namespace maaweb::webui::app {

struct ConfigBootstrap {
    std::unique_ptr<config::ConfigStore> store;
    ListenSpec listen;
    std::string token;
};

// 创建并装载配置，合并三层优先级（CLI > 文件 > 默认），写启动日志。
// 返回 nullopt = 拒启（原因已记日志）。
std::optional<ConfigBootstrap> load_config_bootstrap(
    const std::filesystem::path& data_dir, const DaemonOptions& options);

struct CoreProbeBootstrap {
    core::CoreDirProbe probe;
    bool explicit_dir = false;
};

// 组装 core 候选目录链并探测，按来源分派日志与拒启策略。
// 返回 nullopt = 显式 --core-dir 探测失败拒启（未指定 --skip-core）。
std::optional<CoreProbeBootstrap> probe_core_bootstrap(const DaemonOptions& options,
    const std::filesystem::path& data_dir);

// 解析静态资源来源（MAAWEB_FRONT_DIR > 嵌入 > 目录搜索链），写入 config。
// 返回 false = 显式逃生口目录无效拒启。
bool configure_static_assets(http::HttpServerConfig& config,
    const std::filesystem::path& data_dir);

} // namespace maaweb::webui::app
