#include "core/load_diagnostics.h"

namespace maaweb::webui::core {

namespace {

    // 用 Win32 错误码的固定数值，便于在无 Windows SDK 的平台测试映射。
    std::string_view windows_load_hint(std::uint32_t code)
    {
        switch (code) {
        case 126: // ERROR_MOD_NOT_FOUND
            return "可能缺少依赖 DLL 或 VC++ 运行库。检查 MaaCore 同目录的 onnxruntime、"
                   "opencv 等 DLL 是否齐备，并安装或修复 VCRedist 2015+ x64";
        case 193: // ERROR_BAD_EXE_FORMAT
            return "检查 MaaWeb、MaaCore 和依赖 DLL 的位数与架构是否匹配（x64 / arm64），"
                   "并确认文件完整";
        case 127: // ERROR_PROC_NOT_FOUND
            return "找不到入口点，MaaCore 与依赖 DLL 可能版本不匹配。请完整解压同一版本的 MAA 发布包";
        case 1114: // ERROR_DLL_INIT_FAILED
            return "DLL 初始化失败，MaaCore 或依赖 DLL 可能损坏或版本不匹配。请完整解压同一版本的 MAA 发布包";
        default:
            return "检查依赖 DLL 是否齐备、位数是否匹配（x64）";
        }
    }

    std::string_view library_name(std::string_view path)
    {
        const auto slash = path.find_last_of('/');
        return slash == std::string_view::npos ? path : path.substr(slash + 1);
    }

    std::string_view missing_dependency(std::string_view error)
    {
        // dyld 的首行通常包含被装载的 MaaCore 路径，后续还会列出所有尝试过的路径。
        constexpr std::string_view dyld = "Library not loaded: ";
        if (const auto pos = error.find(dyld); pos != std::string_view::npos) {
            error.remove_prefix(pos + dyld.size());
            const auto name = library_name(error.substr(0, error.find_first_of("\r\n")));
            if (name.ends_with(".dylib") && name != "libMaaCore.dylib") {
                return name;
            }
            return { };
        }

        // glibc / musl 均把缺失项列在原因之前。权限、符号或版本错误也会出现库名。
        constexpr std::string_view musl = "Error loading shared library ";
        const bool is_musl = error.starts_with(musl);
        if (is_musl) {
            error.remove_prefix(musl.size());
        }
        const auto pos = error.find(is_musl ? ": No such file or directory"
                                            : ": cannot open shared object file: No such file or directory");
        if (pos == std::string_view::npos) {
            return { };
        }
        const auto name = library_name(error.substr(0, pos));
        if (name.starts_with("lib") && name != "libMaaCore.so"
            && (name.ends_with(".so") || name.find(".so.") != std::string_view::npos)) {
            return name;
        }
        return { };
    }

} // namespace

std::string windows_load_error(std::uint32_t code, std::string_view system_message)
{
    std::string detail = "LoadLibraryW 失败（GetLastError=" + std::to_string(code) + "）";
    const auto end = system_message.find_last_not_of(" \t\r\n");
    if (end != std::string_view::npos) {
        detail.append(": ").append(system_message.substr(0, end + 1));
    }
    detail.append(" 修复建议：").append(windows_load_hint(code));
    return detail;
}

std::string posix_load_error(std::string_view dlerror_message)
{
    std::string detail = "dlopen 失败: ";
    detail.append(dlerror_message.empty() ? "未知原因" : dlerror_message);
    if (dlerror_message.find("wrong ELF class") != std::string_view::npos
        || dlerror_message.find("incompatible architecture") != std::string_view::npos
        || dlerror_message.find("wrong architecture") != std::string_view::npos) {
        detail += "。检查 MaaWeb、MaaCore 和依赖库的位数与架构是否匹配";
    } else if (const auto name = missing_dependency(dlerror_message); !name.empty()) {
        detail.append("。无法加载依赖库 ").append(name);
        detail += "，请将配套依赖放在 MaaCore 同目录，或在该目录用 ";
        detail += name.ends_with(".dylib") ? "otool -L libMaaCore.dylib" : "ldd libMaaCore.so";
        detail += " 检查依赖";
    } else {
        detail += "。请检查库文件是否完整、可读，MaaCore 与依赖库的版本是否匹配";
    }
    return detail;
}

} // namespace maaweb::webui::core
