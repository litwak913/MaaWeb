#pragma once

#include <cstdint>
#include <filesystem>
#include <nlohmann/json_fwd.hpp>
#include <optional>
#include <string>
#include <string_view>

namespace maaweb::webui::util {

// 通用 JSON 读取默认大小上限（64 MiB），避免误读超大文件撑爆内存。
inline constexpr std::uintmax_t kDefaultMaxJsonBytes = 64ULL * 1024 * 1024;

struct FileFingerprint {
    bool exists = false;
    std::uintmax_t size = 0;
    std::filesystem::file_time_type mtime { };

    bool operator==(const FileFingerprint&) const = default;
};

// 读取普通文件字节；非普通文件、超过 max_bytes 或读取不完整时返回 nullopt。
std::optional<std::string> read_file_bytes(const std::filesystem::path& path, std::uintmax_t max_bytes);

// 读取并解析 JSON（不抛异常）；不可读或解析失败返回 nullopt，不限制顶层类型。
std::optional<nlohmann::json> read_json_file(const std::filesystem::path& path,
    std::uintmax_t max_bytes = kDefaultMaxJsonBytes);

// 原始字节 tmp + rename 原子替换；自动创建父目录，POSIX 权限 0600，失败清理临时文件。
bool write_atomic_bytes(const std::filesystem::path& path, std::string_view bytes, std::string& error);

// JSON 格式化落盘（dump(2) + '\n'）；make_bak 为 true 且目标存在时先滚动 .bak。
bool write_atomic_json(const std::filesystem::path& file, const nlohmann::json& content,
    bool make_bak, std::string& error);

FileFingerprint fingerprint_of(const std::filesystem::path& path);

// 最后修改时间换算为 Unix epoch 毫秒；读取失败返回 nullopt。
std::optional<std::int64_t> file_mtime_ms(const std::filesystem::path& path);

} // namespace maaweb::webui::util
