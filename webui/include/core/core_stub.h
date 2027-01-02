#pragma once

#include "core/maa_core_adapter.h"

#include <chrono>
#include <memory>

namespace maaweb::webui::core {

// Stub 装配参数：步进间隔可注入——
// daemon 装配用真实节奏（默认 150ms/事件，前端日志滚动），
// 契约测试注 1ms 快速跑完。
struct StubConfig {
    std::chrono::milliseconds step_interval { 150 };

    // 仅测试注入。余额识别是黄票商店独有的步骤。
    enum class Exchange {
        Completed,
        Underfunded,
    };
    Exchange green = Exchange::Completed;
    Exchange yellow = Exchange::Completed;
    Exchange red = Exchange::Completed;
    bool yellow_balance_unrecognized = false;
};

// MaaCoreAdapter 的全功能假体（D9）：无 core 环境下的连接 / 任务回放，
// 驱动前端开发与 doctest 契约测试。
//
// 线程模型（对齐真 core 语义）：连接/任务事件回放发生在单回调线程，
// 公共方法可从任意线程并发调用（mutex 保护）；screencap(force_refresh=true)
// 的 AsyncCallInfo 在调用线程锁外投递（仍走规则 3 的无锁投递路径）。
// 回放序列的事实来源：Assistant.cpp / AdbController.cpp / AbstractTask.cpp
// （AsyncCallInfo / ConnectionInfo / TaskChain* / SubTask* 结构）。
class CoreStub : public MaaCoreAdapter {
public:
    // callbacks.on_message 在回放线程触发；config 见 StubConfig
    explicit CoreStub(CoreCallbacks callbacks, StubConfig config = { });
    ~CoreStub() override; // 停止回放线程（join）后销毁

    CoreStub(const CoreStub&) = delete;
    CoreStub& operator=(const CoreStub&) = delete;

    CoreLoadResult load(const CorePaths& paths) override;
    std::string_view mode() const noexcept override { return "stub"; }
    std::string version() const override;
    bool connected() const override;
    bool running() const override;
    AsyncCallId async_connect(const ConnectParams& params) override;
    bool disconnect() override;
    bool set_instance_option(InstanceOptionKey key, std::string_view value) override;
    bool set_connection_extras(std::string_view name, const nlohmann::json& extras) override;
    TaskId append_task(std::string_view type, const nlohmann::json& params) override;
    bool set_task_params(TaskId id, const nlohmann::json& params) override;
    bool start() override;
    bool stop() override;
    bool clear_tasks() override;
    std::optional<std::vector<std::uint8_t>> screencap(bool force_refresh = true) override;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace maaweb::webui::core
