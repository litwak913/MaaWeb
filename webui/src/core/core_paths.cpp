#include "core/core_paths.h"

#include <spdlog/spdlog.h>

#include <optional>

namespace maaweb::webui::core {

namespace {

    // 平台动态库名（Native 轮 dlopen 侧同名解析，此处只做存在性检查）
    std::optional<std::filesystem::path> find_core_lib(const std::filesystem::path& dir)
    {
#if defined(_WIN32)
        const std::filesystem::path lib_names[] = { "MaaCore.dll" };
#elif defined(__APPLE__)
        const std::filesystem::path lib_names[] = { "libMaaCore.dylib" };
#else
        const std::filesystem::path lib_names[] = { "libMaaCore.so" };
#endif
        for (const auto& name : lib_names) {
            std::error_code ec;
            if (std::filesystem::is_regular_file(dir / name, ec)) {
                return dir / name;
            }
        }
        return std::nullopt;
    }

} // namespace

CoreDirProbe probe_core_dir(const std::vector<std::filesystem::path>& candidates)
{
    CoreDirProbe probe;
    for (const auto& dir : candidates) {
        if (dir.empty()) {
            continue;
        }
        std::error_code ec;
        if (!std::filesystem::is_directory(dir, ec)) {
            probe.missing.push_back("目录不存在: " + dir.string());
            spdlog::debug("core 候选目录不可用: {}（目录不存在）", dir.string());
            continue;
        }
        const auto lib_path = find_core_lib(dir);
        const bool has_lib = lib_path.has_value();
        const bool has_resource = std::filesystem::is_directory(dir / "resource", ec);
        if (has_lib && has_resource) {
            probe.found = true;
            probe.dir = dir;
            probe.lib_path = *lib_path;
            probe.detail = "core 目录命中: " + dir.string();
            spdlog::debug("core 候选目录命中: {}（动态库: {}）", dir.string(),
                lib_path->string());
            return probe;
        }
        if (!has_lib) {
            probe.missing.push_back(dir.string() + ": 缺 MaaCore 动态库");
            spdlog::debug("core 候选目录未命中: {}（缺 MaaCore 动态库）", dir.string());
        }
        if (!has_resource) {
            probe.missing.push_back(dir.string() + ": 缺 resource/ 目录");
            spdlog::debug("core 候选目录未命中: {}（缺 resource/ 目录）", dir.string());
        }
    }

    // 人读修复指引（001 core 装载约定：哪个路径、缺什么、怎么修）
    std::string reasons;
    for (const auto& reason : probe.missing) {
        if (!reasons.empty()) {
            reasons += "；";
        }
        reasons += reason;
    }
    probe.detail = "已探测 " + std::to_string(candidates.size()) + " 处候选均未命中（" + reasons
        + "）。修复：将 MAA 官方包的 MaaCore 动态库与 resource/ 目录放入可执行文件同目录，"
          "或以 --core-dir / MAA_CORE_DIR 指定其所在目录";
    return probe;
}

} // namespace maaweb::webui::core
