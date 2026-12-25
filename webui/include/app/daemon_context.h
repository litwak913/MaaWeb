#pragma once

#include "config/config_store.h"
#include "core/maa_core_adapter.h"
#include "tasks/start_coordinator.h"
#include "tasks/task_run_tracker.h"

#include <functional>
#include <memory>
#include <mutex>
#include <string>

namespace maaweb::webui::app {

// 组合根装配后向 HTTP API / 共享操作暴露的非拥有视图。
// 组件生命周期与停机顺序仍由 DaemonApp 独占；本视图只引用其成员，
// 不得跨 DaemonApp 生命周期保存。
struct DaemonContext {
    std::mutex& runtime_mutex;
    config::ConfigStore& config_store;
    std::unique_ptr<core::MaaCoreAdapter>& core_adapter;
    tasks::TaskRunTracker& task_tracker;
    tasks::StartCoordinator& start_coordinator;
    std::string& core_mode;
    // POST /api/shutdown 触发的优雅停机请求（由 run_daemon 注入 ShutdownSignal）
    std::function<void()> request_shutdown;
};

} // namespace maaweb::webui::app
