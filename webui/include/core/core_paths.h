#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace maaweb::webui::core {

#if defined(_WIN32)
inline constexpr char kCoreLibName[] = "MaaCore.dll";
#elif defined(__APPLE__)
inline constexpr char kCoreLibName[] = "libMaaCore.dylib";
#else
inline constexpr char kCoreLibName[] = "libMaaCore.so";
#endif

struct CoreDirProbe {
    bool found = false;
    std::filesystem::path dir; // 命中的候选目录（found 时有效）
    // 命中目录内的 core 动态库完整路径（found 时有效；平台库名与探测一致，
    // 符号链接原样保留——Native dlopen 直接消费，$ORIGIN 语义不受影响）
    std::filesystem::path lib_path;
    std::string detail; // 人读汇总（探测了哪些路径、缺什么、怎么修）
};

// 候选链内逐目录检查：MaaCore 动态库（MaaCore.dll / libMaaCore.so / libMaaCore.dylib）
// + resource/ 目录，二者齐备才算命中。纯函数（可测），daemon 侧组装候选链：
// --core-dir（CLI 显式）> MAA_CORE_DIR > exe 同目录（001 core 装载约定，
// 与配置三层优先级原则一致）。
CoreDirProbe probe_core_dir(const std::vector<std::filesystem::path>& candidates);

} // namespace maaweb::webui::core
