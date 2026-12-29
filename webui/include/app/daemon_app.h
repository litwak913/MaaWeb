#pragma once

#include "main/options.h"

#include <filesystem>
#include <functional>
#include <memory>

namespace maaweb::webui::app {

// daemon 组合根 / 运行时所有者：
// 持有 ConfigStore / MaaCoreAdapter / EventBus / HttpServer / 心跳等全部运行时组件，
// 负责装配、绑定 HTTP handler、注入事件 sink，并固定优雅停机顺序。
// main/daemon 只负责进程初始化（可执行文件路径、日志、信号）与等待停机。
class DaemonApp {
public:
    // 构造只保存参数与数据根目录，不做 I/O、不启动组件。
    // request_shutdown：POST /api/shutdown 的优雅停机回调（可空）。
    DaemonApp(std::filesystem::path data_dir, const DaemonOptions& options,
        std::function<void()> request_shutdown = { });
    ~DaemonApp();

    DaemonApp(const DaemonApp&) = delete;
    DaemonApp& operator=(const DaemonApp&) = delete;

    // 配置装载 → core 目录探测 → HTTP 监听 → 事件总线 → core 装载 → 心跳与自动启动协调器。
    // HTTP 先占用端口，壳可通过 /api/status 的 503 core_not_ready 识别启动中的 daemon。
    // 失败返回 false（结构化原因已写日志），已启动的组件在返回前回收。
    bool start();

    // 优雅停机（幂等）：HTTP → 自动启动协调器 → 心跳 → core adapter → 排空总线 → 重置运行跟踪。
    void stop();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace maaweb::webui::app
