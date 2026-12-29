#pragma once

#include <cstdint>
#include <filesystem>

namespace maaweb::webui::resources {

struct FileFingerprint {
    bool exists = false;
    std::uintmax_t size = 0;
    std::filesystem::file_time_type mtime { };

    bool operator==(const FileFingerprint&) const = default;
};

inline FileFingerprint fingerprint_of(const std::filesystem::path& path)
{
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec)) {
        return { };
    }
    const auto size = std::filesystem::file_size(path, ec);
    if (ec) {
        return { };
    }
    const auto mtime = std::filesystem::last_write_time(path, ec);
    return ec ? FileFingerprint { } : FileFingerprint { true, size, mtime };
}

} // namespace maaweb::webui::resources
