#include "main/signals.h"

#include <atomic>
#include <csignal>
#include <thread>

#if defined(_WIN32)
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <unistd.h>
#endif

namespace maaweb::webui {

namespace {

    std::atomic<ShutdownSignal*> g_shutdown { nullptr };
    std::atomic<unsigned> g_handlers { 0 };
    static_assert(decltype(g_shutdown)::is_always_lock_free && decltype(g_handlers)::is_always_lock_free);

    void request_shutdown(int trigger)
    {
        ++g_handlers;
        if (auto* sig = g_shutdown.load())
            sig->request_with_trigger(trigger);
        --g_handlers;
    }

    void detach_shutdown()
    {
        // 注销不会等其他线程上已经进入的 handler 返回。
        g_shutdown.store(nullptr);
        while (g_handlers.load() != 0)
            std::this_thread::yield();
    }

#if defined(_WIN32)
    BOOL WINAPI handle_console_event(DWORD event)
    {
        switch (event) {
        case CTRL_C_EVENT:
        case CTRL_CLOSE_EVENT:
        case CTRL_SHUTDOWN_EVENT:
        case CTRL_LOGOFF_EVENT:
            request_shutdown(static_cast<int>(ShutdownTrigger::ConsoleEventBase) + static_cast<int>(event));
            return TRUE;
        default:
            return FALSE;
        }
    }
#else
    void handle_posix_signal(int signal_number)
    {
        const int saved_errno = errno;
        request_shutdown(static_cast<int>(ShutdownTrigger::PosixSignalBase) + signal_number);
        errno = saved_errno;
    }
#endif

} // namespace

ShutdownSignal::ShutdownSignal()
{
#if !defined(_WIN32)
    int pipe[2];
#if defined(__linux__)
    if (::pipe2(pipe, O_CLOEXEC) != 0)
        return;
    const bool cloexec = true;
#else
    if (::pipe(pipe) != 0)
        return;
    const bool cloexec = ::fcntl(pipe[0], F_SETFD, FD_CLOEXEC) == 0
        && ::fcntl(pipe[1], F_SETFD, FD_CLOEXEC) == 0;
#endif
    // 仅写端非阻塞：管道满时已有停机请求，handler 无需等待。
    const int flags = ::fcntl(pipe[1], F_GETFL);
    if (!cloexec || flags < 0 || ::fcntl(pipe[1], F_SETFL, static_cast<int>(static_cast<unsigned int>(flags) | static_cast<unsigned int>(O_NONBLOCK))) < 0) {
        ::close(pipe[0]);
        ::close(pipe[1]);
        return;
    }
    pipe_fd_[0] = pipe[0];
    pipe_fd_[1] = pipe[1];
#endif
}

ShutdownSignal::~ShutdownSignal()
{
    if (g_shutdown.load() == this) {
#if defined(_WIN32)
        ::SetConsoleCtrlHandler(handle_console_event, FALSE);
#else
        ::sigaction(SIGINT, &previous_int_, nullptr);
        ::sigaction(SIGTERM, &previous_term_, nullptr);
#endif
        detach_shutdown();
    }
#if !defined(_WIN32)
    if (pipe_fd_[0] >= 0)
        ::close(pipe_fd_[0]);
    if (pipe_fd_[1] >= 0)
        ::close(pipe_fd_[1]);
#endif
}

void ShutdownSignal::request()
{
    request_with_trigger(static_cast<int>(ShutdownTrigger::Caller));
}

void ShutdownSignal::request_with_trigger(int trigger)
{
    int expected = static_cast<int>(ShutdownTrigger::Caller);
    trigger_.compare_exchange_strong(expected, trigger);
#if defined(_WIN32)
    requested_.store(true);
    requested_.notify_all();
#else
    const char byte = '\n';
    while (::write(pipe_fd_[1], &byte, 1) < 0 && errno == EINTR) {
    }
#endif
}

std::string ShutdownSignal::trigger_description() const
{
    const int trigger = trigger_.load();
    if (trigger >= static_cast<int>(ShutdownTrigger::PosixSignalBase)
        && trigger < static_cast<int>(ShutdownTrigger::PosixSignalBase) + 100) {
        const int signal_number = trigger - static_cast<int>(ShutdownTrigger::PosixSignalBase);
        if (signal_number == SIGINT)
            return "POSIX signal SIGINT(2)";
        if (signal_number == SIGTERM)
            return "POSIX signal SIGTERM(15)";
        return "POSIX signal " + std::to_string(signal_number);
    }
    if (trigger >= static_cast<int>(ShutdownTrigger::ConsoleEventBase)
        && trigger < static_cast<int>(ShutdownTrigger::ConsoleEventBase) + 100) {
        return "Windows console event " + std::to_string(trigger - static_cast<int>(ShutdownTrigger::ConsoleEventBase));
    }
    return "HTTP /api/shutdown or caller";
}

void ShutdownSignal::wait()
{
#if defined(_WIN32)
    requested_.wait(false);
#else
    char byte;
    while (::read(pipe_fd_[0], &byte, 1) < 0 && errno == EINTR) {
    }
#endif
}

bool install_shutdown_handler(ShutdownSignal& sig)
{
#if !defined(_WIN32)
    if (sig.pipe_fd_[0] < 0)
        return false;
#endif
    ShutdownSignal* expected = nullptr;
    if (!g_shutdown.compare_exchange_strong(expected, &sig))
        return false;
#if defined(_WIN32)
    if (::SetConsoleCtrlHandler(handle_console_event, TRUE))
        return true;
#else
    struct sigaction action { };
    action.sa_handler = handle_posix_signal;
    sigemptyset(&action.sa_mask);
    if (::sigaction(SIGINT, &action, &sig.previous_int_) == 0) {
        if (::sigaction(SIGTERM, &action, &sig.previous_term_) == 0)
            return true;
        ::sigaction(SIGINT, &sig.previous_int_, nullptr);
    }
#endif
    detach_shutdown();
    return false;
}

} // namespace maaweb::webui
