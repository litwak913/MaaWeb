#include "app/daemon_boot.h"

#include "http/embedded_front.h"
#include "main/version.h"
#include "util/path_encoding.h"

#include <spdlog/spdlog.h>

#include <cstdlib>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace maaweb::webui::app {

namespace {

    std::optional<std::filesystem::path> env_path(const char* narrow_name, const wchar_t* wide_name)
    {
#ifdef _WIN32
        (void)narrow_name;
        // Windows 窄 getenv 按 CP_ACP 编码且无法表达 ACP 外字符，直接读宽环境块。
        if (const wchar_t* value = _wgetenv(wide_name); value != nullptr && *value != L'\0') {
            return std::filesystem::path(value);
        }
#else
        (void)wide_name;
        if (const char* value = std::getenv(narrow_name); value != nullptr && *value != '\0') {
            return std::filesystem::path(value);
        }
#endif
        return std::nullopt;
    }

} // namespace

std::optional<ConfigBootstrap> load_config_bootstrap(
    const std::filesystem::path& data_dir, const DaemonOptions& options)
{
    // --config 覆盖默认路径；版本不支持或主备文件均损坏时拒启。
    const std::filesystem::path config_file
        = options.config_path.value_or(data_dir / "config" / "maaweb.json");
    auto store = std::make_unique<config::ConfigStore>(config_file);
    const auto config_init = store->load_and_init();
    if (!config_init.ok) {
        spdlog::error("配置装载失败，拒绝启动: {}", config_init.error);
        return std::nullopt;
    }

    // ---- 配置优先级：显式 CLI > 配置文件 > 内置默认 ----
    const nlohmann::json config_doc = store->document();
    const ListenSpec listen = config::resolve_listen(options.listen, config_doc);
    const std::string token = config::resolve_token(options.token, config_doc);
    if (!options.listen && !config::doc_listen(config_doc)) {
        const ListenSpec defaults = default_listen();
        spdlog::warn("配置 listen 字段缺失或无效，回退内置默认 {}:{}", defaults.host,
            defaults.port);
    }

    // ---- 启动日志四要素：版本 / 生效 listen / 数据根目录 / core 状态 ----
    spdlog::info("MaaWeb daemon v{} 启动", kWebUiVersion);
    spdlog::info("生效监听地址: {}:{} （来源: {}）", listen.host, listen.port,
        options.listen.has_value()                       ? "命令行"
            : config::doc_listen(config_doc).has_value() ? "配置文件"
                                                         : "内置默认");
    spdlog::info("访问 token 来源: {}", options.token.empty() ? "配置文件" : "命令行");
    spdlog::info("数据根目录: {}", util::path_to_utf8(data_dir));
    spdlog::info("配置文件: {}", util::path_to_utf8(config_file));

    return ConfigBootstrap { std::move(store), listen, token };
}

std::optional<CoreProbeBootstrap> probe_core_bootstrap(const DaemonOptions& options,
    const std::filesystem::path& data_dir)
{
    // 指定 --core-dir 时只探测该目录；否则依次探测 MAA_CORE_DIR 和可执行文件目录。
    std::vector<std::filesystem::path> core_candidates;
    const bool core_dir_explicit = options.core_dir.has_value();
    if (core_dir_explicit) {
        core_candidates.emplace_back(*options.core_dir);
    } else {
        if (auto env_dir = env_path("MAA_CORE_DIR", L"MAA_CORE_DIR"); env_dir.has_value()) {
            core_candidates.emplace_back(std::move(*env_dir));
        }
        core_candidates.push_back(data_dir);
    }
    {
        std::string candidates_log;
        for (const auto& candidate : core_candidates) {
            if (!candidates_log.empty()) {
                candidates_log += ", ";
            }
            candidates_log += util::path_to_utf8(candidate);
        }
        spdlog::debug("core 候选目录链: [{}]（来源: {}）", candidates_log,
            core_dir_explicit ? "--core-dir 显式" : "MAA_CORE_DIR / 可执行文件同目录");
    }
    const core::CoreDirProbe core_probe = core::probe_core_dir(core_candidates);
    if (options.skip_core) {
        spdlog::info("core 装载: --skip-core 已指定，使用 Stub（回放假体）");
    } else if (core_probe.found) {
        spdlog::info("core 目录命中: {}（动态库: {}），Native 装载于服务装配后进行",
            util::path_to_utf8(core_probe.dir), util::path_to_utf8(core_probe.lib_path));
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
    // ---- 静态资源来源解析（D19）：MAAWEB_FRONT_DIR > 嵌入 > 目录搜索链 ----
    if (auto front_override = env_path("MAAWEB_FRONT_DIR", L"MAAWEB_FRONT_DIR");
        front_override.has_value()) {
        // 逃生口语义：指了就必须生效——目录不存在即拒启，不做静默回落
        std::error_code ec;
        const std::filesystem::path override_dir = std::move(*front_override);
        if (!std::filesystem::is_directory(override_dir, ec)) {
            spdlog::error("MAAWEB_FRONT_DIR=\"{}\" 不是有效目录，拒绝启动",
                util::path_to_utf8(override_dir));
            return false;
        }
        config.static_dirs.push_back(override_dir);
        spdlog::info("静态资源来源: MAAWEB_FRONT_DIR=\"{}\"（显式逃生口）",
            util::path_to_utf8(override_dir));
    } else if (http::embedded_available()) {
        config.static_source = http::StaticSource::Embedded;
        spdlog::info("静态资源来源: 嵌入资源（{} 个文件）", http::embedded_file_count());
    } else {
        // 目录搜索链：exe 同目录优先，开发回落源码树
        config.static_dirs.push_back(data_dir / "front" / "dist");
#if defined(MAAWEB_SOURCE_DIR)
        config.static_dirs.push_back(util::utf8_to_path(MAAWEB_SOURCE_DIR) / "front" / "dist");
#endif
        spdlog::info("静态资源来源: 目录搜索链（{} 处，未嵌入构建）", config.static_dirs.size());
    }
    return true;
}

} // namespace maaweb::webui::app
