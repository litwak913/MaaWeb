#include "crash/crash_handler.h"

#include <doctest/doctest.h>

#if !defined(_WIN32)
#include <csignal>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace {

#if !defined(_WIN32)
std::string read_file(const std::filesystem::path& path)
{
    std::ifstream file(path, std::ios::binary);
    std::ostringstream content;
    content << file.rdbuf();
    return content.str();
}

void verify_reinstall_keeps_log_target()
{
    const std::filesystem::path original = std::filesystem::temp_directory_path()
        / ("maaweb-crash-test-" + std::to_string(::getpid()) + "-original.log");
    const std::filesystem::path replacement = std::filesystem::temp_directory_path()
        / ("maaweb-crash-test-" + std::to_string(::getpid()) + "-replacement.log");
    std::error_code ec;
    std::filesystem::remove(original, ec);
    std::filesystem::remove(replacement, ec);

    const pid_t child = ::fork();
    REQUIRE(child >= 0);
    if (child == 0) {
        if (!maaweb::crash::install_handler(original.native().c_str())) {
            ::_exit(2);
        }
        if (!maaweb::crash::install_handler(replacement.native().c_str())) {
            ::_exit(3);
        }
        ::raise(SIGSEGV);
        ::_exit(4);
    }

    int status = 0;
    REQUIRE(::waitpid(child, &status, 0) == child);
    CHECK(WIFSIGNALED(status));
    CHECK(WTERMSIG(status) == SIGSEGV);
    CHECK(read_file(original).find("SIGSEGV") != std::string::npos);
    CHECK_FALSE(std::filesystem::exists(replacement));
    std::filesystem::remove(original, ec);
}

void verify_crash_signal(int signal_number, const char* expected_signal)
{
    const std::filesystem::path path = std::filesystem::temp_directory_path()
        / ("maaweb-crash-test-" + std::to_string(::getpid()) + "-" + std::to_string(signal_number) + ".log");
    std::error_code ec;
    std::filesystem::remove(path, ec);

    const pid_t child = ::fork();
    REQUIRE(child >= 0);
    if (child == 0) {
        if (!maaweb::crash::install_handler(path.native().c_str())) {
            ::_exit(2);
        }
        ::raise(signal_number);
        ::_exit(3);
    }

    int status = 0;
    REQUIRE(::waitpid(child, &status, 0) == child);
    CHECK(WIFSIGNALED(status));
    CHECK(WTERMSIG(status) == signal_number);

    const std::string content = read_file(path);
    CHECK(content.find("捕获崩溃信号 " + std::string(expected_signal) + "("
              + std::to_string(signal_number) + ")")
        != std::string::npos);
    CHECK(content.find("pid ") != std::string::npos);
    CHECK(content.find("tid ") != std::string::npos);
    CHECK(content.find("si_code=") != std::string::npos);
    std::filesystem::remove(path, ec);
}
#endif

} // namespace

#if !defined(_WIN32)
TEST_CASE("崩溃信号处理器写入主日志并以原信号终止")
{
    verify_crash_signal(SIGSEGV, "SIGSEGV");
    verify_crash_signal(SIGABRT, "SIGABRT");
}

TEST_CASE("重复安装处理器保留首次确定的日志目标")
{
    verify_reinstall_keeps_log_target();
}
#endif
