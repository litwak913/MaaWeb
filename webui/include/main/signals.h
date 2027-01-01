#pragma once

#if defined(_WIN32)
#include <atomic>
#else
#include <atomic>
#include <signal.h>
#endif

#include <string>

namespace maaweb::webui {

// 停机触发来源：用于日志区分系统信号与 HTTP/外部调用。
enum class ShutdownTrigger {
    Caller = 0,
    PosixSignalBase = 100,
    ConsoleEventBase = 200,
};

// 停机信号：请求方只投递，等待方阻塞消费。
// 与 AGENTS.md 规则 3（回调只投递）同一哲学：信号 handler 内禁止做任何别的事。
class ShutdownSignal {
public:
    ShutdownSignal();
    ~ShutdownSignal();

    ShutdownSignal(const ShutdownSignal&) = delete;
    ShutdownSignal& operator=(const ShutdownSignal&) = delete;

    // 请求停机（HTTP / 壳等普通线程调用）。
    // POSIX handler 仅写非阻塞管道；Windows 控制台回调在普通线程上通知原子变量。
    void request();

    // 阻塞直到收到停机请求。
    void wait();

    // 返回触发停机的来源描述（供 wait 返回后写日志；信号 handler 只记录原子编号）。
    std::string trigger_description() const;

    // 供信号 handler / 控制台回调记录触发编号后投递；普通调用方用 request()。
    void request_with_trigger(int trigger);

private:
    friend bool install_shutdown_handler(ShutdownSignal& sig);

    std::atomic<int> trigger_ { static_cast<int>(ShutdownTrigger::Caller) };

#if defined(_WIN32)
    std::atomic<bool> requested_ { false };
#else
    struct sigaction previous_int_ { };
    struct sigaction previous_term_ { };
    // self-pipe：Linux 信号 handler 只 write 一个字节（async-signal-safe）。
    // 相比在 handler 内直接操作 mutex/cv，可彻底规避"handler 打断持锁线程"的死锁窗口
    // 与"通知早于 wait 入睡"的丢失唤醒窗口。
    int pipe_fd_[2] = { -1, -1 };
#endif
};

// 注册平台停机信号 -> sig.request()：
//   POSIX:   SIGINT / SIGTERM（sigaction）
//   Windows: CTRL_C / CTRL_CLOSE / CTRL_SHUTDOWN / CTRL_LOGOFF（SetConsoleCtrlHandler）
// 失败返回 false（调用方按启动失败处理）。
bool install_shutdown_handler(ShutdownSignal& sig);

} // namespace maaweb::webui
