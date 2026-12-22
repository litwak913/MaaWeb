#include "app/daemon_boot.h"

#include "http/embedded_front.h"
#include "main/version.h"

#include <spdlog/spdlog.h>

#include <cstdlib>
#include <memory>
#include <utility>
#include <vector>

namespace maaweb::webui::app {

std::optional<ConfigBootstrap> load_config_bootstrap(
    const std::filesystem::path& data_dir, const DaemonOptions& options)
{
    // ---- [M1 · 配置装载]（Q2c：exe 同目录默认，--config 覆盖）----
    // 拒启类失败（version 不识别 / 主备双坏）结构化报错退出
    // （001 迁移策略：不做静默猜测）
    const std::filesystem::path config_file
        = options.config_path.value_or(data_dir / "config" / "maaweb.json");
    auto store = std::make_unique<config::ConfigStore>(config_file);
    const auto config_init = store->load_and_init();
    if (!config_init.ok) {
        spdlog::error("配置装载失败，拒绝启动: {}", config_init.error);
        return std::nullopt;
    }

    // ---- Q4 三层优先级落地：显式 CLI > 配置文件 > 内置默认 ----
    const nlohmann::json config_doc = store->document();
    const ListenSpec listen = config::resolve_listen(options.listen, config_doc);
    const std::string token = config::resolve_token(options.token, config_doc);
    if (!options.listen && !config::doc_listen(config_doc)) {
        spdlog::warn("配置 listen 字段缺失或无效，回退内置默认 {}:{}",
            kDefaultListen.host, kDefaultListen.port);
    }

    // ---- 启动日志四要素：版本 / 生效 listen / 数据根目录 / core 状态 ----
    spdlog::info("MaaWeb daemon v{} 启动", kWebUiVersion);
    spdlog::info("生效监听地址: {}:{} （来源: {}）", listen.host, listen.port,
        options.listen.has_value()                       ? "命令行"
            : config::doc_listen(config_doc).has_value() ? "配置文件"
                                                         : "内置默认");
    spdlog::info("访问 token 来源: {}", options.token.empty() ? "配置文件" : "命令行");
    spdlog::info("数据根目录: {}", data_dir.string());
    spdlog::info("配置文件: {}", config_file.string());

    return ConfigBootstrap { std::move(store), listen, token };
}

std::optional<CoreProbeBootstrap> probe_core_bootstrap(const DaemonOptions& options,
    const std::filesystem::path& data_dir)
{
    // ---- [M2 · core 装配探测]（001 core 装载约定；Native 轮 D-a）----
    // 候选链三层优先级（001）：--core-dir（CLI 显式）> MAA_CORE_DIR > exe 同目录。
    // 显式 --core-dir 独占候选链（CLI 显式即整体覆盖，与配置三层优先级同款），
    // 探测/装载失败一律拒启——显式意图不容静默回落（D-a）
    std::vector<std::filesystem::path> core_candidates;
    const bool core_dir_explicit = options.core_dir.has_value();
    if (core_dir_explicit) {
        core_candidates.emplace_back(*options.core_dir);
    } else {
        if (const char* env_dir = std::getenv("MAA_CORE_DIR");
            env_dir != nullptr && *env_dir != '\0') {
            core_candidates.emplace_back(env_dir);
        }
        core_candidates.push_back(data_dir);
    }
    {
        std::string candidates_log;
        for (const auto& candidate : core_candidates) {
            if (!candidates_log.empty()) {
                candidates_log += ", ";
            }
            candidates_log += candidate.string();
        }
        spdlog::debug("core 候选目录链: [{}]（来源: {}）", candidates_log,
            core_dir_explicit ? "--core-dir 显式" : "MAA_CORE_DIR / 可执行文件同目录");
    }
    const core::CoreDirProbe core_probe = core::probe_core_dir(core_candidates);
    if (options.skip_core) {
        spdlog::info("core 装载: --skip-core 已指定，使用 Stub（回放假体）");
    } else if (core_probe.found) {
        spdlog::info("core 目录命中: {}（动态库: {}），Native 装载于服务装配后进行",
            core_probe.dir.string(), core_probe.lib_path.string());
    } else if (core_dir_explicit) {
        spdlog::error("显式 --core-dir 探测失败，拒绝启动: {}", core_probe.detail);
        return std::nullopt;
    } else {
        spdlog::warn("未找到可用的 core 目录，自动降级 Stub: {}", core_probe.detail);
    }

    return CoreProbeBootstrap { core_probe, core_dir_explicit };
}

bool configure_static_assets(http::HttpServerConfig& config,
    const std::filesystem::path& data_dir)
{
    // ---- 静态资源来源解析（D19）：MAAWEB_FRONT_DIR 逃生口 > 嵌入 > 目录搜索链 ----
    if (const char* front_override = std::getenv("MAAWEB_FRONT_DIR");
        front_override != nullptr && *front_override != '\0') {
        // 逃生口语义：指了就必须生效——目录不存在即拒启，不做静默回落
        std::error_code ec;
        const std::filesystem::path override_dir { front_override };
        if (!std::filesystem::is_directory(override_dir, ec)) {
            spdlog::error("MAAWEB_FRONT_DIR=\"{}\" 不是有效目录，拒绝启动", override_dir.string());
            return false;
        }
        config.static_dirs.push_back(override_dir);
        spdlog::info("静态资源来源: MAAWEB_FRONT_DIR=\"{}\"（显式逃生口）", override_dir.string());
    } else if (http::embedded_available()) {
        config.static_source = http::StaticSource::Embedded;
        spdlog::info("静态资源来源: 嵌入资源（{} 个文件）", http::embedded_file_count());
    } else {
        // 目录搜索链（Q3b/Q14a）：exe 同目录优先，开发回落源码树
        config.static_dirs.push_back(data_dir / "front" / "dist");
#if defined(MAAWEB_SOURCE_DIR)
        config.static_dirs.push_back(std::filesystem::path { MAAWEB_SOURCE_DIR } / "front" / "dist");
#endif
        spdlog::info("静态资源来源: 目录搜索链（{} 处，未嵌入构建）", config.static_dirs.size());
    }
    return true;
}

} // namespace maaweb::webui::app
