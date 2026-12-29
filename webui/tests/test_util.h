#pragma once

#include <cstdlib>
#include <filesystem>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <system_error>

namespace maaweb::test {

inline std::optional<std::filesystem::path> native_core_dir()
{
    if (const char* dir = std::getenv("MAAWEB_TEST_CORE_DIR")) {
        return std::filesystem::path(dir);
    }
    return std::nullopt;
}

struct TempDir {
    const std::filesystem::path path;

    TempDir()
        : path(create())
    {
    }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;

    ~TempDir()
    {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }

private:
    static std::filesystem::path create()
    {
        const auto root = std::filesystem::temp_directory_path();
        std::random_device random;
        for (int i = 0; i < 16; ++i) {
            auto dir = root / ("maaweb-test-" + std::to_string(random()));
            if (std::filesystem::create_directory(dir)) {
                return dir;
            }
        }
        throw std::runtime_error("无法创建唯一的测试临时目录");
    }
};

} // namespace maaweb::test
