#include "daemon_process.h"

#include <chrono>
#include <string_view>
#include <thread>

#if defined(_WIN32)
#include <windows.h>
#else
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace maaweb::entry {

namespace {

#if !defined(_WIN32)
    int decode_wait_status(int status)
    {
        if (WIFEXITED(status))
            return WEXITSTATUS(status);
        if (WIFSIGNALED(status))
            return 128 + WTERMSIG(status);
        return -1;
    }
#endif

#if defined(_WIN32)
    bool widen_utf8(std::string_view text, std::wstring& out)
    {
        if (text.empty()) {
            out.clear();
            return true;
        }
        const int size = ::MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
            text.data(), static_cast<int>(text.size()), nullptr, 0);
        if (size <= 0)
            return false;
        out.resize(static_cast<std::size_t>(size));
        return ::MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
                   static_cast<int>(text.size()), out.data(), size)
            == size;
    }

    // Windows CreateProcess 命令行引用规则（CommandLineToArgvW 兼容）
    std::wstring quote_windows_arg(const std::wstring& arg)
    {
        if (arg.empty())
            return L"\"\"";
        if (arg.find_first_of(L" \t\n\v\"") == std::wstring::npos)
            return arg;
        std::wstring out = L"\"";
        std::size_t backslashes = 0;
        for (const wchar_t ch : arg) {
            if (ch == L'\\') {
                ++backslashes;
            } else if (ch == L'"') {
                out.append(backslashes * 2 + 1, L'\\');
                out.push_back(L'"');
                backslashes = 0;
            } else {
                out.append(backslashes, L'\\');
                backslashes = 0;
                out.push_back(ch);
            }
        }
        out.append(backslashes * 2, L'\\');
        out.push_back(L'"');
        return out;
    }
#endif

} // namespace

std::optional<SpawnedProcess> spawn_daemon(const std::filesystem::path& exe,
    const std::vector<std::string>& args, std::string& error)
{
#if defined(_WIN32)
    std::wstring command_line = quote_windows_arg(exe.wstring());
    for (const std::string& arg : args) {
        std::wstring wide_arg;
        if (!widen_utf8(arg, wide_arg)) {
            error = "daemon 启动参数不是合法 UTF-8，无法转换为宽字符命令行";
            return std::nullopt;
        }
        command_line.push_back(L' ');
        command_line += quote_windows_arg(wide_arg);
    }
    std::vector<wchar_t> mutable_command(command_line.begin(), command_line.end());
    mutable_command.push_back(L'\0');

    SECURITY_ATTRIBUTES sa { };
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    HANDLE nul = ::CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (nul == INVALID_HANDLE_VALUE) {
        error = "无法打开 NUL 设备 (GetLastError=" + std::to_string(::GetLastError()) + ")";
        return std::nullopt;
    }

    STARTUPINFOW startup { };
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = nul;
    startup.hStdOutput = nul;
    startup.hStdError = nul;

    PROCESS_INFORMATION info { };
    const BOOL ok = ::CreateProcessW(exe.c_str(), mutable_command.data(), nullptr, nullptr,
        /*bInheritHandles=*/TRUE, CREATE_NEW_PROCESS_GROUP | CREATE_NO_WINDOW, nullptr, nullptr,
        &startup, &info);
    const DWORD last_error = ::GetLastError();
    ::CloseHandle(nul);
    if (!ok) {
        error = "CreateProcessW 失败 (GetLastError=" + std::to_string(last_error) + ")";
        return std::nullopt;
    }
    ::CloseHandle(info.hThread);
    SpawnedProcess process;
    process.handle = info.hProcess;
    process.pid = info.dwProcessId;
    return process;
#else
    std::vector<std::string> storage;
    storage.reserve(args.size() + 1);
    storage.push_back(exe.string());
    storage.insert(storage.end(), args.begin(), args.end());
    std::vector<char*> argv;
    argv.reserve(storage.size() + 1);
    for (std::string& item : storage)
        argv.push_back(item.data());
    argv.push_back(nullptr);

    const pid_t pid = ::fork();
    if (pid < 0) {
        error = "fork 失败 (errno=" + std::to_string(errno) + ")";
        return std::nullopt;
    }
    if (pid == 0) {
        // 子进程：脱离终端/进程组，stdio 指向 /dev/null，exec 自身 --no-gui。
        (void)::setsid();
        const int devnull = ::open("/dev/null", O_RDWR);
        if (devnull >= 0) {
            (void)::dup2(devnull, STDIN_FILENO);
            (void)::dup2(devnull, STDOUT_FILENO);
            (void)::dup2(devnull, STDERR_FILENO);
            if (devnull > STDERR_FILENO)
                (void)::close(devnull);
        }
        ::execv(exe.c_str(), argv.data());
        ::_exit(127);
    }

    SpawnedProcess process;
    process.pid = static_cast<int>(pid);
    return process;
#endif
}

bool process_has_exited(SpawnedProcess& process, int& exit_code)
{
    if (!process.valid())
        return false;
#if defined(_WIN32)
    const DWORD wait = ::WaitForSingleObject(static_cast<HANDLE>(process.handle), 0);
    if (wait != WAIT_OBJECT_0)
        return false;
    DWORD code = 0;
    if (::GetExitCodeProcess(static_cast<HANDLE>(process.handle), &code))
        exit_code = static_cast<int>(code);
    else
        exit_code = -1;
    ::CloseHandle(static_cast<HANDLE>(process.handle));
    process.handle = nullptr;
    process.pid = 0;
    return true;
#else
    int status = 0;
    const pid_t result = ::waitpid(static_cast<pid_t>(process.pid), &status, WNOHANG);
    if (result == 0)
        return false;
    if (result == static_cast<pid_t>(process.pid)) {
        exit_code = decode_wait_status(status);
    } else {
        exit_code = -1;
    }
    process.pid = 0;
    return true;
#endif
}

bool wait_for_process(SpawnedProcess& process, int timeout_ms, int& exit_code)
{
    if (!process.valid())
        return false;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms > 0 ? timeout_ms : 0);
    for (;;) {
        if (process_has_exited(process, exit_code))
            return true;
        if (std::chrono::steady_clock::now() >= deadline)
            return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
}

void release_process(SpawnedProcess& process)
{
#if defined(_WIN32)
    if (process.handle != nullptr) {
        ::CloseHandle(static_cast<HANDLE>(process.handle));
    }
    process.handle = nullptr;
    process.pid = 0;
#else
    // POSIX：不 waitpid，子进程脱离后由 init 接管；壳存活期间的僵尸风险
    // 仅出现在超时放弃收尾的异常路径，可接受。
    process.pid = 0;
#endif
}

} // namespace maaweb::entry
