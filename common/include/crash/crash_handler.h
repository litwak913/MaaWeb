#pragma once

namespace maaweb::crash {

#if defined(_WIN32)
using NativePathChar = wchar_t;
#else
using NativePathChar = char;
#endif

// 安装致命崩溃处理器：把崩溃信息以 async-signal-safe 方式直接追加到 log_file，
// 然后恢复系统默认处理并重新触发原始崩溃。
//   POSIX:   SIGSEGV / SIGBUS / SIGFPE / SIGILL / SIGABRT / SIGTRAP / SIGSYS
//   Windows: SetUnhandledExceptionFilter 捕获未处理结构化异常，并监听 SIGABRT
// 不通过 spdlog（handler 内禁止锁 / 堆分配），只做固定栈缓冲格式化与系统写调用。
// 路径使用平台原生字符，避免依赖 std::filesystem / UTF-8 转换。
//
// 同一模块内首次成功的非空路径确定落盘目标；后续调用只重新挂接系统处理器，
// 不替换文件目标。entry 与 webui 静态链接时各自持有处理器状态，系统层面后安装者生效。
// 可在加载 MaaCore 前安装；MaaCore 会注册自己的信号处理器，因此加载完成后需再次调用覆盖。
// 返回 false 表示至少一个平台处理器注册失败（仍会保留其余已注册项）。
bool install_handler(const NativePathChar* log_file) noexcept;

} // namespace maaweb::crash
