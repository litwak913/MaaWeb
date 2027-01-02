#pragma once

#include "config/config_store.h"
#include "core/maa_core_adapter.h"
#include "resources/stage_catalog.h"
#include "tasks/infrast.h"
#include "tasks/start_coordinator.h"
#include "tasks/task_run_tracker.h"

#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>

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
    // POST /api/shutdown 触发的优雅停机请求（由 run_daemon 注入 ShutdownSignal）
    const std::function<void()>& request_shutdown;
    resources::StageCatalog& stage_catalog;
    const std::filesystem::path& data_dir;
    // 启动预检的 subtask 日志，含跳过原因与仍执行的回落告警。
    std::function<void(const nlohmann::json&)> publish_skip;
    // 自定义基建方案逻辑 ID → 受控目录内绝对路径与时段快照。
    tasks::InfrastPlanResolver infrast_resolver;
    // 读取决策快照前等待已经入槽的执行记录处理完毕。
    std::function<void()> flush_task_records;
};

} // namespace maaweb::webui::app
