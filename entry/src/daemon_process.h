#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace maaweb::entry {

// M4 shell 后台 daemon 子进程句柄（平台薄封装）。
struct SpawnedProcess {
#if defined(_WIN32)
    void* handle = nullptr; // HANDLE
    unsigned long pid = 0;
#else
    int pid = 0;
#endif

    bool valid() const
    {
#if defined(_WIN32)
        return handle != nullptr;
#else
        return pid > 0;
#endif
    }
};

// 以独立/分离方式启动 `exe <args...>`；stdio 指向空设备，壳退出/被杀不联动子进程。
// 失败返回 nullopt 并写 error（人读原因）。
std::optional<SpawnedProcess> spawn_daemon(const std::filesystem::path& exe,
    const std::vector<std::string>& args, std::string& error);

// 非阻塞查询：子进程已退出则回收句柄并返回 true（exit_code 有效）
bool process_has_exited(SpawnedProcess& process, int& exit_code);

// 等待子进程退出（轮询）；超时返回 false 且 kept 仍可继续等待/释放。
bool wait_for_process(SpawnedProcess& process, int timeout_ms, int& exit_code);

// 不等待、不终止子进程，仅释放父侧句柄/记录（子进程继续运行）。
void release_process(SpawnedProcess& process);

} // namespace maaweb::entry
