#include "util/file_io.h"

#include "test_util.h"

#include <atomic>
#include <chrono>
#include <system_error>
#include <thread>

#ifdef _WIN32
#include <windows.h>
#endif

namespace {
using Json = nlohmann::json;
using maaweb::test::TempDir;
using maaweb::test::write_text;
namespace util = maaweb::webui::util;

bool has_temp_leftover(const std::filesystem::path& dir)
{
    for (const auto& entry : std::filesystem::directory_iterator(dir)) {
        if (entry.path().filename().string().find(".tmp") != std::string::npos) {
            return true;
        }
    }
    return false;
}
} // namespace

TEST_CASE("util 原子写字节：自动建目录、二进制往返与覆盖替换")
{
    TempDir tmp;
    const auto file = tmp.path / "nested" / "dir" / "data.bin";
    const std::string binary("ab\0cd", 5);
    std::string error;

    REQUIRE(util::write_atomic_bytes(file, binary, error));
    CHECK(util::read_file_bytes(file, 5) == std::optional<std::string>(binary));
    CHECK_FALSE(has_temp_leftover(file.parent_path()));

    const std::string next = "replacement";
    REQUIRE(util::write_atomic_bytes(file, next, error));
    CHECK(util::read_file_bytes(file, next.size()) == std::optional<std::string>(next));
    CHECK_FALSE(has_temp_leftover(file.parent_path()));
}

TEST_CASE("util 原子写权限：新建与覆盖后 POSIX 均为 0600")
{
#ifndef _WIN32
    TempDir tmp;
    const auto file = tmp.path / "secret.json";
    std::string error;

    REQUIRE(util::write_atomic_json(file, Json { { "token", "abc" } }, false, error));
    const auto expected = std::filesystem::perms::owner_read | std::filesystem::perms::owner_write;
    CHECK(std::filesystem::status(file).permissions() == expected);

    std::filesystem::permissions(file, std::filesystem::perms::all);
    REQUIRE(util::write_atomic_bytes(file, "bytes", error));
    CHECK(std::filesystem::status(file).permissions() == expected);
#endif
}

TEST_CASE("util 原子写 JSON：dump 格式与 .bak 滚动时机")
{
    TempDir tmp;
    const auto file = tmp.path / "maaweb.json";
    const Json v1 { { "version", 1 } };
    const Json v2 { { "version", 2 } };
    const Json v3 { { "version", 3 } };
    std::string error;

    REQUIRE(util::write_atomic_json(file, v1, /*make_bak=*/true, error));
    CHECK(maaweb::test::read_text(file) == v1.dump(2) + "\n");
    CHECK_FALSE(std::filesystem::exists(file.string() + ".bak"));

    REQUIRE(util::write_atomic_json(file, v2, /*make_bak=*/false, error));
    CHECK_FALSE(std::filesystem::exists(file.string() + ".bak"));
#ifndef _WIN32
    std::filesystem::permissions(file, std::filesystem::perms::all);
#endif

    REQUIRE(util::write_atomic_json(file, v3, /*make_bak=*/true, error));
    CHECK(maaweb::test::read_text(file) == v3.dump(2) + "\n");
    CHECK(maaweb::test::read_text(file.string() + ".bak") == v2.dump(2) + "\n");
#ifndef _WIN32
    const auto expected = std::filesystem::perms::owner_read | std::filesystem::perms::owner_write;
    CHECK(std::filesystem::status(file.string() + ".bak").permissions() == expected);
#endif

    // 覆盖备份同样保留旧主文件原始字节且为 0600
    const std::string raw_v3 = "{ \"version\": 3 }\n";
    write_text(file, raw_v3);
#ifndef _WIN32
    std::filesystem::permissions(file, std::filesystem::perms::all);
#endif
    const Json v4 { { "version", 4 } };
    REQUIRE(util::write_atomic_json(file, v4, /*make_bak=*/true, error));
    CHECK(maaweb::test::read_text(file) == v4.dump(2) + "\n");
    CHECK(maaweb::test::read_text(file.string() + ".bak") == raw_v3);
#ifndef _WIN32
    CHECK(std::filesystem::status(file.string() + ".bak").permissions() == expected);
#endif

    // .bak 无法写入时整体失败且主文件保持原样
    std::filesystem::remove(file.string() + ".bak");
    REQUIRE(std::filesystem::create_directory(file.string() + ".bak"));
    error.clear();
    CHECK_FALSE(util::write_atomic_json(file, v1, /*make_bak=*/true, error));
    CHECK_FALSE(error.empty());
    CHECK(maaweb::test::read_text(file) == v4.dump(2) + "\n");

    // 主文件存在却无法读取时中止提交，不覆盖主文件
    const auto unreadable = tmp.path / "unreadable.json";
    REQUIRE(std::filesystem::create_directory(unreadable));
    const auto marker = tmp.path / "unreadable.json.bak";
    write_text(marker, "keep");
    error.clear();
    CHECK_FALSE(util::write_atomic_json(unreadable, v1, /*make_bak=*/true, error));
    CHECK_FALSE(error.empty());
    CHECK(std::filesystem::is_directory(unreadable));
    CHECK(maaweb::test::read_text(marker) == "keep");
}

TEST_CASE("util 限长读取：大小边界、空文件与非法路径")
{
    TempDir tmp;
    const auto file = tmp.path / "payload.bin";
    write_text(file, "12345678");

    CHECK(util::read_file_bytes(file, 8) == std::optional<std::string>("12345678"));
    CHECK_FALSE(util::read_file_bytes(file, 7).has_value());
    CHECK_FALSE(util::read_file_bytes(tmp.path / "missing", 100).has_value());
    CHECK_FALSE(util::read_file_bytes(tmp.path, 100).has_value());

    const auto empty = tmp.path / "empty";
    write_text(empty, "");
    const auto empty_bytes = util::read_file_bytes(empty, 100);
    REQUIRE(empty_bytes.has_value());
    CHECK(empty_bytes->empty());
}

TEST_CASE("util 读取快照：原子替换轮换只读到完整旧版或新版")
{
    TempDir tmp;
    const auto file = tmp.path / "snapshot.json";
    const Json short_json { { "version", 1 }, { "items", Json::array() } };
    const Json long_json { { "version", 2 }, { "items", std::string(8192, 'x') } };
    const auto short_bytes = short_json.dump();
    const auto long_bytes = long_json.dump();
    REQUIRE(short_bytes.size() != long_bytes.size());
    std::string error;
    REQUIRE(util::write_atomic_bytes(file, short_bytes, error));

    std::atomic<bool> done { false };
    std::atomic<int> write_failures { 0 };
    std::thread writer([&] {
        std::string err;
        for (int i = 0; i < 1500; ++i) {
            const auto& bytes = (i % 2 == 0) ? long_bytes : short_bytes;
            if (!util::write_atomic_bytes(file, bytes, err)) {
                write_failures.fetch_add(1, std::memory_order_relaxed);
            }
        }
        done.store(true, std::memory_order_release);
    });

    std::size_t reads = 0;
    std::size_t old_reads = 0;
    std::size_t new_reads = 0;
    bool mismatch = false;
    std::string bad;
    while (!done.load(std::memory_order_acquire)) {
        const auto got = util::read_file_bytes(file, util::kDefaultMaxJsonBytes);
        ++reads;
        if (!got) {
            mismatch = true;
            bad = "<nullopt>";
            break;
        }
        if (*got == short_bytes) {
            ++old_reads;
        } else if (*got == long_bytes) {
            ++new_reads;
        } else {
            mismatch = true;
            bad = "partial/other size=" + std::to_string(got->size());
            break;
        }
    }
    writer.join();

    CHECK_MESSAGE(!mismatch, bad);
    CHECK(write_failures.load() == 0);
    CHECK(reads > 0);
    CHECK(old_reads > 0);
    CHECK(new_reads > 0);
}

#ifdef _WIN32
TEST_CASE("util 读取：Windows 打开文件期间允许原子替换")
{
    TempDir tmp;
    const auto file = tmp.path / "snapshot.json";
    write_text(file, R"({"version":1})");
    const HANDLE handle = ::CreateFileW(file.c_str(), GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL,
        nullptr);
    REQUIRE(handle != INVALID_HANDLE_VALUE);

    std::string error;
    const bool replaced = util::write_atomic_bytes(file, R"({"version":2})", error);
    ::CloseHandle(handle);

    REQUIRE_MESSAGE(replaced, error);
    CHECK(util::read_file_bytes(file, 100) == std::optional<std::string>(R"({"version":2})"));
}
#endif

TEST_CASE("util JSON 读取：顶层类型透传、损坏拒绝与 max_bytes 约束")
{
    TempDir tmp;
    const auto obj_file = tmp.path / "obj.json";
    write_text(obj_file, R"({"a":1})");
    const auto obj = util::read_json_file(obj_file);
    REQUIRE(obj.has_value());
    CHECK(obj->is_object());
    CHECK_FALSE(util::read_json_file(obj_file, 4).has_value());

    const auto arr_file = tmp.path / "arr.json";
    write_text(arr_file, "[1,2]");
    const auto arr = util::read_json_file(arr_file);
    REQUIRE(arr.has_value());
    CHECK(arr->is_array());

    const auto bad_file = tmp.path / "bad.json";
    write_text(bad_file, "{broken");
    CHECK_FALSE(util::read_json_file(bad_file).has_value());
    CHECK_FALSE(util::read_json_file(tmp.path / "none.json").has_value());
}

TEST_CASE("util 文件元信息：指纹变化与 mtime 毫秒")
{
    TempDir tmp;
    const auto file = tmp.path / "stages.json";
    write_text(file, "1234");

    const auto missing = util::fingerprint_of(tmp.path / "absent");
    CHECK_FALSE(missing.exists);
    CHECK_FALSE(util::file_mtime_ms(tmp.path / "absent").has_value());

    const auto fp1 = util::fingerprint_of(file);
    REQUIRE(fp1.exists);
    CHECK(fp1.size == 4);
    const auto mtime1 = util::file_mtime_ms(file);
    REQUIRE(mtime1.has_value());

    write_text(file, "123456");
    const auto fp2 = util::fingerprint_of(file);
    CHECK(fp2.exists);
    CHECK(fp2.size == 6);
    CHECK(fp2 != fp1);

    const auto now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch())
                            .count();
    CHECK(*mtime1 > now_ms - 10'000);
    CHECK(*mtime1 < now_ms + 10'000);
}
