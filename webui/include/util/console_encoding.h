#pragma once

#ifdef _WIN32
#include <windows.h>
#endif

namespace maaweb::webui::util {

// 控制台附着期间临时切到 UTF-8 代码页，使 UTF-8 日志/stderr 文本正常显示；
// 析构恢复原代码页，避免子进程退出后污染父终端。无控制台时为空操作。
class ConsoleUtf8Scope {
public:
#ifdef _WIN32
    ConsoleUtf8Scope() noexcept
    {
        DWORD mode = 0;
        if (::GetConsoleMode(::GetStdHandle(STD_OUTPUT_HANDLE), &mode)) {
            active_out_ = true;
            old_out_cp_ = ::GetConsoleOutputCP();
            ::SetConsoleOutputCP(CP_UTF8);
        }
        if (::GetConsoleMode(::GetStdHandle(STD_INPUT_HANDLE), &mode)) {
            active_in_ = true;
            old_in_cp_ = ::GetConsoleCP();
            ::SetConsoleCP(CP_UTF8);
        }
    }

    ~ConsoleUtf8Scope()
    {
        if (active_out_) {
            ::SetConsoleOutputCP(old_out_cp_);
        }
        if (active_in_) {
            ::SetConsoleCP(old_in_cp_);
        }
    }

    ConsoleUtf8Scope(const ConsoleUtf8Scope&) = delete;
    ConsoleUtf8Scope& operator=(const ConsoleUtf8Scope&) = delete;

private:
    bool active_out_ = false;
    bool active_in_ = false;
    unsigned int old_out_cp_ = 0;
    unsigned int old_in_cp_ = 0;
#else
    ConsoleUtf8Scope() noexcept = default;
#endif
};

} // namespace maaweb::webui::util
