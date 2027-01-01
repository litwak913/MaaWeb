#include "crash/crash_handler.h"

#include "crash/crash_format.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <initializer_list>

#if defined(_WIN32)
#include <windows.h>

#include <csignal>
#include <cstdlib>
#else
#include <cerrno>
#include <csignal>
#include <ctime>
#include <fcntl.h>
#include <unistd.h>
#if defined(__linux__)
#include <sys/syscall.h>
#endif
#endif

namespace maaweb::crash {

namespace {

    void append_prefix(LineWriter& out, const LocalTime& time, std::uint64_t pid, std::int64_t tid) noexcept
    {
        out.append_timestamp(time);
        out.append("[critical] [pid ");
        out.append_unsigned(pid);
        out.append("] [tid ");
        out.append_signed(tid);
        out.append("] ");
    }

#if !defined(_WIN32)
    constexpr std::size_t kLogPathCapacity = 4096;
    char g_log_path[kLogPathCapacity] = { };
    std::int64_t g_local_utc_offset_seconds = 0;
    std::atomic<bool> g_crash_handler_active { false };
    static_assert(std::atomic<bool>::is_always_lock_free);

    std::int64_t now_epoch_ms() noexcept
    {
        struct timespec ts { };
        if (::clock_gettime(CLOCK_REALTIME, &ts) != 0) {
            return 0;
        }
        return static_cast<std::int64_t>(ts.tv_sec) * 1000 + ts.tv_nsec / 1000000;
    }

    std::int64_t detect_local_utc_offset_seconds() noexcept
    {
#if defined(__linux__) || defined(__APPLE__) || defined(__FreeBSD__)
        const std::time_t now = std::time(nullptr);
        std::tm local { };
        if (::localtime_r(&now, &local) == nullptr) {
            return 0;
        }
        return static_cast<std::int64_t>(local.tm_gmtoff);
#else
        return 0;
#endif
    }

    LocalTime current_local_time() noexcept
    {
        return local_time_from_epoch_ms(now_epoch_ms(), g_local_utc_offset_seconds);
    }

    long current_tid() noexcept
    {
#if defined(__linux__) && defined(SYS_gettid)
        return static_cast<long>(::syscall(SYS_gettid));
#else
        return 0;
#endif
    }

    void write_all(int fd, const char* data, std::size_t size) noexcept
    {
        while (size > 0) {
            const ssize_t written = ::write(fd, data, size);
            if (written > 0) {
                data += written;
                size -= static_cast<std::size_t>(written);
            } else if (written < 0 && errno == EINTR) {
                continue;
            } else {
                break;
            }
        }
    }

    const char* signal_name(int signal_number) noexcept
    {
        switch (signal_number) {
#if defined(SIGSEGV)
        case SIGSEGV:
            return "SIGSEGV";
#endif
#if defined(SIGABRT)
        case SIGABRT:
            return "SIGABRT";
#endif
#if defined(SIGFPE)
        case SIGFPE:
            return "SIGFPE";
#endif
#if defined(SIGILL)
        case SIGILL:
            return "SIGILL";
#endif
#if defined(SIGBUS)
        case SIGBUS:
            return "SIGBUS";
#endif
#if defined(SIGTRAP)
        case SIGTRAP:
            return "SIGTRAP";
#endif
#if defined(SIGSYS)
        case SIGSYS:
            return "SIGSYS";
#endif
        default:
            return "UNKNOWN";
        }
    }

    void terminate_with_default_action(int signal_number) noexcept
    {
        struct sigaction dfl { };
        dfl.sa_handler = SIG_DFL;
        sigemptyset(&dfl.sa_mask);
        ::sigaction(signal_number, &dfl, nullptr);
        sigset_t unblock;
        sigemptyset(&unblock);
        sigaddset(&unblock, signal_number);
        ::sigprocmask(SIG_UNBLOCK, &unblock, nullptr);
        ::kill(::getpid(), signal_number);
        ::_exit(128 + signal_number);
    }

    void handle_fatal_signal(int signal_number, siginfo_t* info, void* /*context*/) noexcept
    {
        const int saved_errno = errno;
        if (!g_crash_handler_active.exchange(true)) {
            char buffer[512];
            LineWriter out(buffer, sizeof(buffer));
            append_prefix(out, current_local_time(), static_cast<std::uint64_t>(::getpid()),
                static_cast<std::int64_t>(current_tid()));
            out.append("捕获崩溃信号 ");
            out.append(signal_name(signal_number));
            out.append('(');
            out.append_signed(signal_number);
            out.append(')');
            if (info != nullptr) {
                out.append(" si_code=");
                out.append_signed(info->si_code);
                if (info->si_code > 0
                    && (signal_number == SIGSEGV || signal_number == SIGBUS || signal_number == SIGFPE
                        || signal_number == SIGILL || signal_number == SIGTRAP)) {
                    out.append(" address=");
                    out.append_hex(reinterpret_cast<std::uintptr_t>(info->si_addr));
                }
            }
            out.append('\n');

            if (g_log_path[0] != '\0') {
                const int fd = ::open(g_log_path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
                if (fd >= 0) {
                    write_all(fd, buffer, out.size());
                    ::close(fd);
                }
            }
            write_all(STDERR_FILENO, buffer, out.size());
        }
        errno = saved_errno;
        terminate_with_default_action(signal_number);
    }
#else
    HANDLE g_log_handle = INVALID_HANDLE_VALUE;
    std::atomic<bool> g_crash_handler_active { false };
    static_assert(std::atomic<bool>::is_always_lock_free);

    LocalTime current_local_time() noexcept
    {
        SYSTEMTIME time { };
        ::GetLocalTime(&time);
        LocalTime result;
        result.year = time.wYear;
        result.month = time.wMonth;
        result.day = time.wDay;
        result.hour = time.wHour;
        result.minute = time.wMinute;
        result.second = time.wSecond;
        result.millisecond = time.wMilliseconds;
        return result;
    }

    void write_handle(HANDLE handle, const char* data, std::size_t size) noexcept
    {
        if (handle == nullptr || handle == INVALID_HANDLE_VALUE) {
            return;
        }
        DWORD written = 0;
        ::WriteFile(handle, data, static_cast<DWORD>(size), &written, nullptr);
    }

    const char* signal_name(int signal_number) noexcept
    {
        switch (signal_number) {
        case SIGSEGV:
            return "SIGSEGV";
        case SIGABRT:
            return "SIGABRT";
        case SIGFPE:
            return "SIGFPE";
        case SIGILL:
            return "SIGILL";
        default:
            return "UNKNOWN";
        }
    }

    void write_crash_line(const char* line, std::size_t size) noexcept
    {
        write_handle(g_log_handle, line, size);
        write_handle(::GetStdHandle(STD_ERROR_HANDLE), line, size);
    }

    LONG WINAPI handle_unhandled_exception(EXCEPTION_POINTERS* pointers) noexcept
    {
        if (!g_crash_handler_active.exchange(true)) {
            const EXCEPTION_RECORD* record = pointers != nullptr ? pointers->ExceptionRecord : nullptr;
            const DWORD code = record != nullptr ? record->ExceptionCode : 0;
            const void* address = record != nullptr ? record->ExceptionAddress : nullptr;

            char buffer[512];
            LineWriter out(buffer, sizeof(buffer));
            append_prefix(out, current_local_time(), static_cast<std::uint64_t>(::GetCurrentProcessId()),
                static_cast<std::int64_t>(::GetCurrentThreadId()));
            out.append("未处理异常 exception_code=");
            out.append_hex(static_cast<std::uint64_t>(code));
            out.append(" address=");
            out.append_hex(reinterpret_cast<std::uintptr_t>(address));
            if (code == EXCEPTION_ACCESS_VIOLATION && record != nullptr && record->NumberParameters >= 2) {
                out.append(" access=");
                out.append(record->ExceptionInformation[0] != 0 ? "write" : "read");
                out.append(" fault_address=");
                out.append_hex(static_cast<std::uint64_t>(record->ExceptionInformation[1]));
            }
            out.append('\n');
            write_crash_line(buffer, out.size());
        }
        // 交回系统/WER 按默认未处理异常流程处理（保留 dump 收集）。
        return EXCEPTION_CONTINUE_SEARCH;
    }

    void handle_abort_signal(int signal_number) noexcept
    {
        if (!g_crash_handler_active.exchange(true)) {
            char buffer[256];
            LineWriter out(buffer, sizeof(buffer));
            append_prefix(out, current_local_time(), static_cast<std::uint64_t>(::GetCurrentProcessId()),
                static_cast<std::int64_t>(::GetCurrentThreadId()));
            out.append("捕获崩溃信号 ");
            out.append(signal_name(signal_number));
            out.append('(');
            out.append_unsigned(static_cast<std::uint64_t>(signal_number));
            out.append(")\n");
            write_crash_line(buffer, out.size());
        }
        std::signal(signal_number, SIG_DFL);
        std::raise(signal_number);
        std::_Exit(128 + signal_number);
    }
#endif

} // namespace

bool install_handler(const NativePathChar* log_file) noexcept
{
#if defined(_WIN32)
    if (g_log_handle == INVALID_HANDLE_VALUE && log_file != nullptr && log_file[0] != L'\0') {
        g_log_handle = ::CreateFileW(log_file, FILE_APPEND_DATA,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_ALWAYS,
            FILE_ATTRIBUTE_NORMAL, nullptr);
    }
    ::SetUnhandledExceptionFilter(handle_unhandled_exception);
    const auto previous_abort = std::signal(SIGABRT, handle_abort_signal);
    return previous_abort != SIG_ERR;
#else
    if (g_log_path[0] == '\0' && log_file != nullptr && log_file[0] != '\0') {
        std::size_t length = 0;
        while (log_file[length] != '\0') {
            ++length;
        }
        if (length < sizeof(g_log_path)) {
            for (std::size_t i = 0; i <= length; ++i) {
                g_log_path[i] = log_file[i];
            }
        }
    }
    g_local_utc_offset_seconds = detect_local_utc_offset_seconds();

    struct sigaction action { };
    action.sa_sigaction = handle_fatal_signal;
    sigemptyset(&action.sa_mask);
    action.sa_flags = SA_SIGINFO | SA_RESETHAND | SA_NODEFER;
    bool ok = true;
    for (const int signal_number : { SIGSEGV, SIGBUS, SIGFPE, SIGILL, SIGABRT, SIGTRAP
#ifdef SIGSYS
             ,
             SIGSYS
#endif
         }) {
        if (::sigaction(signal_number, &action, nullptr) != 0) {
            ok = false;
        }
    }
    return ok;
#endif
}

} // namespace maaweb::crash
