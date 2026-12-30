#include "core/core_paths.h"

#include "util/path_encoding.h"

namespace maaweb::webui::core {

CoreDirProbe probe_core_dir(const std::vector<std::filesystem::path>& candidates)
{
    CoreDirProbe probe;
    std::string reasons;
    const auto missing = [&](const std::string& reason) {
        if (!reasons.empty())
            reasons += "；";
        reasons += reason;
    };
    for (const auto& dir : candidates) {
        if (dir.empty()) {
            continue;
        }
        const std::string dir_utf8 = util::path_to_utf8(dir);
        std::error_code ec;
        if (!std::filesystem::is_directory(dir, ec)) {
            missing("目录不存在: " + dir_utf8);
            continue;
        }
        const auto lib_path = dir / kCoreLibName;
        const bool has_lib = std::filesystem::is_regular_file(lib_path, ec);
        const bool has_resource = std::filesystem::is_directory(dir / "resource", ec);
        if (has_lib && has_resource) {
            probe.found = true;
            probe.dir = dir;
            probe.lib_path = lib_path;
            probe.detail = "core 目录命中: " + dir_utf8;
            return probe;
        }
        if (!has_lib) {
            missing(dir_utf8 + ": 缺 " + kCoreLibName);
        }
        if (!has_resource) {
            missing(dir_utf8 + ": 缺 resource/ 目录");
        }
    }

    // 人读修复指引：哪个路径、缺什么、怎么修。
    probe.detail = "已探测 " + std::to_string(candidates.size()) + " 处候选均未命中（" + reasons
        + "）。修复：将 MAA 官方包的 MaaCore 动态库与 resource/ 目录放入可执行文件同目录，"
          "或以 --core-dir / MAA_CORE_DIR 指定其所在目录";
    return probe;
}

} // namespace maaweb::webui::core
