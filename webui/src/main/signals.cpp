#include "main/signals.h"

#if defined(_WIN32)
#include <windows.h>
#else
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <unistd.h>
#endif

namespace maaweb::webui {

namespace {
    ShutdownSignal* g_shutdown = nullptr;
}

ShutdownSignal::ShutdownSignal()
{
#if !defined(_WIN32)
    if (::pipe2(pipe_fd_, O_CLOEXEC) == 0) {
        // 写端非阻塞：连按多次 Ctrl+C 时管道写满即忽略，handler 永不阻塞
        const int flags = ::fcntl(pipe_fd_[1], F_GETFL, 0);
        ::fcntl(pipe_fd_[1], F_SETFL, flags | O_NONBLOCK);
    }
#endif
}

ShutdownSignal::~ShutdownSignal()
{
#if !defined(_WIN32)
    if (pipe_fd_[0] >= 0)
        ::close(pipe_fd_[0]);
    if (pipe_fd_[1] >= 0)
        ::close(pipe_fd_[1]);
#endif
}

void ShutdownSignal::request()
{
    requested_.store(true, std::memory_order_release);

#if defined(_WIN32)
    {
        const std::lock_guard<std::mutex> lock(mutex_); // 状态变化在锁内完成，杜绝丢失唤醒
    }
    cv_.notify_all();
#else
    if (pipe_fd_[1] >= 0) {
        const char byte = '\n';
        const auto written = ::write(pipe_fd_[1], &byte, 1);
        (void)written; // 非阻塞写端：失败（管道满）即忽略
    }
#endif
}

void ShutdownSignal::wait()
{
#if defined(_WIN32)
    std::unique_lock<std::mutex> lock(mutex_);
    cv_.wait(lock, [&] { return requested_.load(std::memory_order_acquire); });
#else
    for (;;) {
        char byte = 0;
        const auto n = ::read(pipe_fd_[0], &byte, 1);
        if (n == 1)
            break;
        if (n < 0 && errno == EINTR)
            continue;
        // 管道异常（创建失败 / fd 无效）：宁可误停不可挂死
        break;
    }
    requested_.store(true, std::memory_order_release);
#endif
}

#if defined(_WIN32)

namespace {

    BOOL WINAPI handle_console_event(DWORD event)
    {
        switch (event) {
        case CTRL_C_EVENT:
        case CTRL_CLOSE_EVENT:
        case CTRL_SHUTDOWN_EVENT:
        case CTRL_LOGOFF_EVENT:
            if (g_shutdown != nullptr)
                g_shutdown->request();
            // 返回 TRUE 阻止默认终止路径，把停机交回主线程的优雅停机骨架
            return TRUE;
        default:
            return FALSE;
        }
    }

} // namespace

bool install_shutdown_handler(ShutdownSignal& sig)
{
    g_shutdown = &sig;
    return ::SetConsoleCtrlHandler(handle_console_event, TRUE) != 0;
}

#else // !defined(_WIN32)

namespace {

    void handle_posix_signal(int)
    {
        // handler 内只投递，不做任何其他事（Q12）
        if (g_shutdown != nullptr)
            g_shutdown->request();
    }

} // namespace

bool install_shutdown_handler(ShutdownSignal& sig)
{
    g_shutdown = &sig;

    struct sigaction action { };
    action.sa_handler = handle_posix_signal;
    sigemptyset(&action.sa_mask);
    // 不设 SA_RESTART：阻塞调用被打断后由各组件自行决定如何收尾
    action.sa_flags = 0;

    if (::sigaction(SIGINT, &action, nullptr) != 0)
        return false;
    if (::sigaction(SIGTERM, &action, nullptr) != 0)
        return false;
    return true;
}

#endif

} // namespace maaweb::webui
