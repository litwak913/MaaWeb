#include "util/file_io.h"

#include "util/path_encoding.h"

#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstring>
#include <fstream>
#include <system_error>
#include <vector>

#ifdef _WIN32
#include <process.h>
#include <windows.h>
#else
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace maaweb::webui::util {

#ifdef _WIN32
namespace {
    bool replace_file_windows(const std::filesystem::path& tmp, const std::filesystem::path& target,
        std::error_code& ec)
    {
        const HANDLE handle = ::CreateFileW(tmp.c_str(), DELETE | SYNCHRONIZE,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
            FILE_ATTRIBUTE_NORMAL, nullptr);
        if (handle == INVALID_HANDLE_VALUE) {
            ec = std::error_code(::GetLastError(), std::system_category());
            return false;
        }
        std::error_code abs_ec;
        const auto absolute_target = std::filesystem::absolute(target, abs_ec);
        const std::wstring target_name = abs_ec ? target.native() : absolute_target.native();
        const std::size_t name_bytes = target_name.size() * sizeof(wchar_t);
        if (name_bytes > MAXDWORD - sizeof(FILE_RENAME_INFO)) {
            ::CloseHandle(handle);
            ec = std::error_code(ERROR_FILENAME_EXCED_RANGE, std::system_category());
            return false;
        }
        // 缓冲区按 Win32 惯例多留一个宽字符终止位（并包含结构体尾部对齐空间）。
        std::vector<char> buffer(sizeof(FILE_RENAME_INFO) + name_bytes, 0);
        auto* info = reinterpret_cast<FILE_RENAME_INFO*>(buffer.data());
        info->Flags = FILE_RENAME_FLAG_REPLACE_IF_EXISTS | FILE_RENAME_FLAG_POSIX_SEMANTICS;
        info->RootDirectory = nullptr;
        info->FileNameLength = static_cast<DWORD>(name_bytes);
        std::memcpy(info->FileName, target_name.c_str(), name_bytes + sizeof(wchar_t));
        const bool ok = ::SetFileInformationByHandle(
                            handle, FileRenameInfoEx, info, static_cast<DWORD>(buffer.size()))
            != FALSE;
        const DWORD rename_error = ok ? ERROR_SUCCESS : ::GetLastError();
        ::CloseHandle(handle);
        if (ok) {
            return true;
        }
        // 旧系统/文件系统不支持 POSIX 语义重命名时退回 MoveFileEx。
        if (rename_error == ERROR_INVALID_PARAMETER || rename_error == ERROR_INVALID_FUNCTION
            || rename_error == ERROR_NOT_SUPPORTED) {
            if (::MoveFileExW(tmp.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING)) {
                return true;
            }
            ec = std::error_code(::GetLastError(), std::system_category());
            return false;
        }
        ec = std::error_code(rename_error, std::system_category());
        return false;
    }
} // namespace
#endif

std::optional<std::string> read_file_bytes(const std::filesystem::path& path, std::uintmax_t max_bytes)
{
    // 长度与内容取自同一个已打开的文件对象，避免按路径取长度后文件被原子替换导致错配。
#ifdef _WIN32
    // 允许读期间被原子替换（重命名覆盖），否则 Windows 上替换会因共享模式失败。
    const HANDLE handle = ::CreateFileW(path.c_str(), GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        return std::nullopt;
    }
    BY_HANDLE_FILE_INFORMATION file_info { };
    if (!::GetFileInformationByHandle(handle, &file_info)
        || (file_info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        ::CloseHandle(handle);
        return std::nullopt;
    }
    LARGE_INTEGER file_size { };
    if (!::GetFileSizeEx(handle, &file_size) || file_size.QuadPart < 0) {
        ::CloseHandle(handle);
        return std::nullopt;
    }
    const auto size = static_cast<std::uintmax_t>(file_size.QuadPart);
    if (size > max_bytes || size > std::string().max_size()) {
        ::CloseHandle(handle);
        return std::nullopt;
    }
    std::string content(static_cast<std::size_t>(size), '\0');
    std::size_t offset = 0;
    while (offset < content.size()) {
        const auto remaining = content.size() - offset;
        const DWORD chunk = remaining > (1u << 30) ? (1u << 30) : static_cast<DWORD>(remaining);
        DWORD read = 0;
        if (!::ReadFile(handle, content.data() + offset, chunk, &read, nullptr) || read == 0) {
            ::CloseHandle(handle);
            return std::nullopt;
        }
        offset += read;
    }
    ::CloseHandle(handle);
    return content;
#else
    int fd = -1;
    do {
        fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    } while (fd < 0 && errno == EINTR);
    if (fd < 0) {
        return std::nullopt;
    }
    struct stat st { };
    if (::fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size < 0) {
        ::close(fd);
        return std::nullopt;
    }
    const auto size = static_cast<std::uintmax_t>(st.st_size);
    if (size > max_bytes || size > std::string().max_size()) {
        ::close(fd);
        return std::nullopt;
    }
    std::string content(static_cast<std::size_t>(size), '\0');
    std::size_t offset = 0;
    while (offset < content.size()) {
        const auto n = ::read(fd, content.data() + offset, content.size() - offset);
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n <= 0) {
            ::close(fd);
            return std::nullopt;
        }
        offset += static_cast<std::size_t>(n);
    }
    ::close(fd);
    return content;
#endif
}

std::optional<nlohmann::json> read_json_file(const std::filesystem::path& path,
    std::uintmax_t max_bytes)
{
    auto bytes = read_file_bytes(path, max_bytes);
    if (!bytes) {
        return std::nullopt;
    }
    auto doc = nlohmann::json::parse(*bytes, nullptr, /*allow_exceptions=*/false);
    if (doc.is_discarded()) {
        return std::nullopt;
    }
    return doc;
}

bool write_atomic_bytes(const std::filesystem::path& path, std::string_view bytes, std::string& error)
{
    std::error_code ec;
    const auto parent = path.parent_path();
    if (!parent.empty()) {
        std::filesystem::create_directories(parent, ec);
        if (ec) {
            error = "目录创建失败: " + ec.message();
            return false;
        }
    }

    std::filesystem::path tmp;
#ifdef _WIN32
    // 唯一临时名避免多进程/并发写同一目标时互相覆盖 .tmp（对齐 POSIX mkstemp 唯一性）。
    static std::atomic<unsigned long long> temp_counter { 0 };
    tmp = path;
    tmp += ".tmp." + std::to_string(static_cast<unsigned long long>(_getpid())) + "."
        + std::to_string(temp_counter.fetch_add(1, std::memory_order_relaxed));
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) {
            error = "临时文件打开失败（" + path_to_utf8(tmp) + "）";
            return false;
        }
        out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        out.close();
        if (!out.good()) {
            std::filesystem::remove(tmp, ec);
            error = "临时文件写入失败（" + path_to_utf8(tmp) + "）";
            return false;
        }
    }
#else
    // 从创建起仅属主可读写，避免其他用户在收紧权限前打开含 token 的文件。
    std::string name = path.string() + ".tmp.XXXXXX";
    const int fd = ::mkstemp(name.data());
    if (fd < 0) {
        error = "临时文件创建失败（" + name + "）: " + std::strerror(errno);
        return false;
    }
    tmp = std::filesystem::path(name);
    std::string_view remaining = bytes;
    bool written = ::fchmod(fd, S_IRUSR | S_IWUSR) == 0;
    while (written && !remaining.empty()) {
        const auto n = ::write(fd, remaining.data(), remaining.size());
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n <= 0) {
            written = false;
            break;
        }
        remaining.remove_prefix(static_cast<std::size_t>(n));
    }
    if (::close(fd) != 0) {
        written = false;
    }
    if (!written) {
        std::filesystem::remove(tmp, ec);
        error = "临时文件写入失败（" + path_to_utf8(tmp) + "）";
        return false;
    }
#endif

#ifdef _WIN32
    if (!replace_file_windows(tmp, path, ec)) {
        error = "原子替换失败: " + ec.message();
        std::error_code cleanup_ec;
        std::filesystem::remove(tmp, cleanup_ec);
        return false;
    }
#else
    std::filesystem::rename(tmp, path, ec);
    if (ec) {
        error = "原子替换失败: " + ec.message();
        std::filesystem::remove(tmp, ec);
        return false;
    }
#endif
    return true;
}

bool write_atomic_json(const std::filesystem::path& file, const nlohmann::json& content,
    bool make_bak, std::string& error)
{
    std::error_code ec;
    if (make_bak) {
        // 主文件存在才滚动 .bak（首建/恢复回写路径不碰备份——恢复源即 .bak 本身）
        if (std::filesystem::exists(file, ec)) {
            const auto old_bytes = read_file_bytes(file, kDefaultMaxJsonBytes);
            if (!old_bytes) {
                error = "备份读取失败（" + path_to_utf8(file) + "）";
                return false;
            }
            std::filesystem::path backup = file;
            backup += ".bak";
            if (!write_atomic_bytes(backup, *old_bytes, error)) {
                error = "备份写入失败: " + error;
                return false;
            }
        }
    }

    if (!write_atomic_bytes(file, content.dump(2) + '\n', error)) {
        return false;
    }
    spdlog::debug("JSON 文件已原子写盘: {}（备份滚动={}）", path_to_utf8(file), make_bak);
    return true;
}

FileFingerprint fingerprint_of(const std::filesystem::path& path)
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

std::optional<std::int64_t> file_mtime_ms(const std::filesystem::path& path)
{
    std::error_code ec;
    const auto mtime = std::filesystem::last_write_time(path, ec);
    if (ec) {
        return std::nullopt;
    }
    const auto sys_now = std::chrono::system_clock::now();
    const auto file_now = std::filesystem::file_time_type::clock::now();
    const auto sys_tp = std::chrono::time_point_cast<std::chrono::milliseconds>(
        sys_now + std::chrono::duration_cast<std::chrono::system_clock::duration>(mtime - file_now));
    return std::chrono::duration_cast<std::chrono::milliseconds>(sys_tp.time_since_epoch()).count();
}

} // namespace maaweb::webui::util
