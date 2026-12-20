#pragma once

#include <atomic>

#if defined(_WIN32)
#include <condition_variable>
#include <mutex>
#endif

namespace maaweb::webui {

// 停机信号：请求方只投递，等待方阻塞消费。
// 与 AGENTS.md 规则 3（回调只投递）同一哲学：信号 handler 内禁止做任何别的事（Q12）。
class ShutdownSignal {
public:
    ShutdownSignal();
    ~ShutdownSignal();

    ShutdownSignal(const ShutdownSignal&) = delete;
    ShutdownSignal& operator=(const ShutdownSignal&) = delete;

    // 请求停机。
    // Linux 下仅做 atomic store + 非阻塞管道写入（async-signal-safe），可从信号 handler 调用；
    // Windows 下控制台事件回调运行在普通线程，走 mutex/cv 安全路径。
    void request();

    // 阻塞直到收到停机请求。
    void wait();

private:
    std::atomic<bool> requested_ { false };

#if defined(_WIN32)
    std::mutex mutex_;
    std::condition_variable cv_;
#else
    // self-pipe：Linux 信号 handler 只 write 一个字节（async-signal-safe）。
    // 相比在 handler 内直接操作 mutex/cv，可彻底规避"handler 打断持锁线程"的死锁窗口
    // 与"通知早于 wait 入睡"的丢失唤醒窗口。
    int pipe_fd_[2] = { -1, -1 };
#endif
};

// 注册平台停机信号 -> sig.request()：
//   Linux:   SIGINT / SIGTERM（sigaction）
//   Windows: CTRL_C / CTRL_CLOSE / CTRL_SHUTDOWN / CTRL_LOGOFF（SetConsoleCtrlHandler）
// 失败返回 false（调用方按启动失败处理）。
bool install_shutdown_handler(ShutdownSignal& sig);

} // namespace maaweb::webui
