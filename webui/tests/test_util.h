#pragma once

#include "core/core_stub.h"

#include <doctest/doctest.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <vector>

namespace maaweb::test {

inline std::optional<std::filesystem::path> native_core_dir()
{
#ifdef _WIN32
    if (const wchar_t* dir = _wgetenv(L"MAAWEB_TEST_CORE_DIR"); dir != nullptr && *dir != L'\0') {
        return std::filesystem::path(dir);
    }
#else
    if (const char* dir = std::getenv("MAAWEB_TEST_CORE_DIR"); dir != nullptr && *dir != '\0') {
        return std::filesystem::path(dir);
    }
#endif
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

inline void write_text(const std::filesystem::path& path, std::string_view content)
{
    std::filesystem::create_directories(path.parent_path());
    std::ofstream out { path, std::ios::binary | std::ios::trunc };
    out.exceptions(std::ios::badbit | std::ios::failbit);
    out << content;
    out.close();
}

inline std::string read_text(const std::filesystem::path& path)
{
    std::ifstream in { path, std::ios::binary };
    in.exceptions(std::ios::badbit | std::ios::failbit);
    return { std::istreambuf_iterator<char> { in }, std::istreambuf_iterator<char> { } };
}

inline nlohmann::json make_doc(const char* host, int port, const char* token)
{
    return {
        { "version", 1 },
        { "listen", { { "host", host }, { "port", port }, { "token", token } } },
    };
}

// 仅用于没有通知的状态变化，例如完成事件发出后 running() 才复位。
template <typename Probe>
bool eventually_true(Probe probe, std::chrono::milliseconds timeout = std::chrono::seconds(5))
{
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < deadline) {
        if (probe()) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return probe();
}

namespace core = webui::core;

inline core::StubConfig fast_stub()
{
    return core::StubConfig { std::chrono::milliseconds(1) };
}

// 先声明 Collector，再构造使用其回调的 adapter，确保回调线程先退出。
class Collector {
public:
    struct Entry {
        core::AsstMsgId msg;
        nlohmann::json details;
    };

    core::CoreCallbacks callbacks()
    {
        return core::CoreCallbacks { [this](core::AsstMsgId msg, std::string_view details) {
            std::lock_guard lock(mutex_);
            entries_.push_back({ msg, nlohmann::json::parse(details) });
            cv_.notify_all();
        } };
    }

    bool wait_for(std::size_t count)
    {
        std::unique_lock lock(mutex_);
        return cv_.wait_for(lock, std::chrono::seconds(5), [&] { return entries_.size() >= count; });
    }

    bool wait_for_msg(core::AsstMsg msg)
    {
        std::unique_lock lock(mutex_);
        return cv_.wait_for(lock, std::chrono::seconds(5), [&] {
            return std::ranges::any_of(entries_,
                [&](const Entry& e) { return e.msg == static_cast<core::AsstMsgId>(msg); });
        });
    }

    std::optional<nlohmann::json> wait_for_async_result(core::AsyncCallId call_id,
        std::chrono::milliseconds timeout = std::chrono::seconds(5))
    {
        std::optional<nlohmann::json> result;
        std::unique_lock lock(mutex_);
        cv_.wait_for(lock, timeout, [&] {
            for (const auto& entry : entries_) {
                if (entry.msg == static_cast<core::AsstMsgId>(core::AsstMsg::AsyncCallInfo)
                    && entry.details.value("async_call_id", 0) == call_id) {
                    result.emplace(entry.details);
                    return true;
                }
            }
            return false;
        });
        return result;
    }

    std::vector<Entry> entries() const
    {
        std::lock_guard lock(mutex_);
        return entries_;
    }

private:
    mutable std::mutex mutex_;
    std::condition_variable cv_;
    std::vector<Entry> entries_;
};

inline void connect_stub(core::CoreStub& stub, Collector& collector)
{
    const auto id = stub.async_connect({ "adb", "127.0.0.1:5555", "General" });
    REQUIRE(id > 0);
    const auto result = collector.wait_for_async_result(id);
    REQUIRE(result.has_value());
    REQUIRE(result->at("what") == "Connect");
    REQUIRE(result->at("details").at("ret") == true);
    REQUIRE(stub.connected());
}

} // namespace maaweb::test
