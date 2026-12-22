#include "core/core_stub.h"

#include <nlohmann/json.hpp>

#include <condition_variable>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace maaweb::webui::core {

namespace {

    // 已知任务类型白名单（Q15a）：对齐 MaaCore Assistant.cpp 发布分支
    // （MaaWpfGui MaaService.AsstTaskType 19 型 + VideoRecognition；Debug 仅
    // ASST_DEBUG 构建可见，不登记），白名单外返回 0——与真 core 行为同构
    const char* const kKnownTaskTypes[] = {
        "StartUp",
        "CloseDown",
        "Fight",
        "Award",
        "Mall",
        "Infrast",
        "Recruit",
        "Roguelike",
        "Copilot",
        "SSSCopilot",
        "ParadoxCopilot",
        "SingleStep",
        "VideoRecognition",
        "Depot",
        "OperBox",
        "Reclamation",
        "StrongholdProtocol",
        "SwitchTheme",
        "Custom",
        "OperProgress",
    };

    bool is_known_task_type(std::string_view type)
    {
        for (const char* known : kKnownTaskTypes) {
            if (type == known) {
                return true;
            }
        }
        return false;
    }

    // TouchMode 值域（core Assistant.cpp:176-259 实测：白名单外 Log.error + false；
    // 与 Stub 首轮副本的差异补齐——MacPlayTools / MaaFwAdb(弃用，core 回落 maatouch)）
    bool is_valid_touch_mode(std::string_view value)
    {
        return value == "minitouch" || value == "maatouch" || value == "adb" || value == "MumuExtras"
            || value == "ModAvdExtras" || value == "MaaFw" || value == "MacPlayTools"
            || value == "MaaFwAdb";
    }

    // screencap 假图：1x1 RGBA 透明 PNG（68 字节，chunk CRC 已验证；
    // 契约测试只断言 PNG magic，前端可直接 <img src="data:image/png;base64,...">）
    constexpr std::uint8_t kStubPng[] = {
        0x89,
        0x50,
        0x4E,
        0x47,
        0x0D,
        0x0A,
        0x1A,
        0x0A, // signature
        0x00,
        0x00,
        0x00,
        0x0D,
        0x49,
        0x48,
        0x44,
        0x52, // IHDR
        0x00,
        0x00,
        0x00,
        0x01,
        0x00,
        0x00,
        0x00,
        0x01, // 1 x 1
        0x08,
        0x06,
        0x00,
        0x00,
        0x00,
        0x1F,
        0x15,
        0xC4,
        0x89, // 8-bit RGBA
        0x00,
        0x00,
        0x00,
        0x0B,
        0x49,
        0x44,
        0x41,
        0x54, // IDAT
        0x78,
        0xDA,
        0x63,
        0x60,
        0x00,
        0x02,
        0x00,
        0x00,
        0x05,
        0x00,
        0x01,
        0xE9,
        0xFA,
        0xDC,
        0xD8,
        0x00,
        0x00,
        0x00,
        0x00,
        0x49,
        0x45,
        0x4E,
        0x44,
        0xAE,
        0x42,
        0x60,
        0x82, // IEND
    };

    // 每链回放的原子任务步数（确定性优先，固定 3 步）
    constexpr int kSubTaskSteps = 3;

    // 回调线程步进等待的结果
    enum class WaitResult {
        Continue, // 正常到点
        Cancelled, // stop() 请求（任务回放专用）
        Stopped, // 线程停机（析构路径）
    };

} // namespace

struct CoreStub::Impl {

    struct PendingTask {
        TaskId id = kInvalidTaskId;
        std::string type;
        nlohmann::json params;
    };

    // 待回放作业（单 worker 串行，同一时刻至多一个 pending）
    struct Job {
        enum class Kind {
            Connect,
            Replay,
        } kind = Kind::Connect;
        ConnectParams connect_params;
        AsyncCallId connect_id = kInvalidAsyncCallId;
    };

    Impl(CoreCallbacks cbs, StubConfig cfg)
        : callbacks(std::move(cbs))
        , config(cfg)
    {
        worker = std::thread([this] { run(); });
    }

    CoreCallbacks callbacks;
    StubConfig config;

    std::thread worker;
    std::mutex mutex;
    std::condition_variable cv;

    // ---- 锁内状态 ----
    bool thread_stop = false; // 仅析构路径置位
    bool loaded = false;
    bool connected_ = false;
    bool running_ = false;
    bool cancel_requested = false; // stop() 置位，回放结束时复位
    bool has_job = false;
    Job pending_job;
    std::vector<PendingTask> tasks;
    TaskId next_task_id = 1;
    AsyncCallId next_call_id = 1;

    // ---- 回调投递（回放线程调用；绝不持锁调用——规则 3 禁锁链）----

    void emit(AsstMsg msg, const nlohmann::json& details)
    {
        if (callbacks.on_message) {
            callbacks.on_message(static_cast<AsstMsgId>(msg), details.dump());
        }
    }

    // 步进等待：到点 Continue；stop()/停机被唤醒时对应值
    WaitResult wait_step()
    {
        std::unique_lock lock(mutex);
        const bool signalled = cv.wait_for(lock, config.step_interval, [&] {
            return thread_stop || cancel_requested;
        });
        if (thread_stop) {
            return WaitResult::Stopped;
        }
        if (signalled && cancel_requested) {
            return WaitResult::Cancelled;
        }
        return WaitResult::Continue;
    }

    // ---- 回放脚本（事实来源：AdbController.cpp / Assistant.cpp / AbstractTask.cpp）----

    // 连接回放：UuidGot → Connected → AsyncCallInfo(ret)；失败路径 __fail__：
    // ConnectFailed → AsyncCallInfo(ret=false)
    void replay_connect(const Job& job)
    {
        const auto begin = std::chrono::steady_clock::now();
        const bool fail = job.connect_params.address == kStubFailAddress;
        nlohmann::json details = {
            { "adb", job.connect_params.adb_path },
            { "address", job.connect_params.address },
            { "config", job.connect_params.config },
        };
        // UuidGot/Connected 的 details 内补 uuid（AdbController.cpp:1338/:1454 同款）
        nlohmann::json details_with_uuid = details;
        details_with_uuid["uuid"] = "STUB-DEVICE";

        if (!fail) {
            if (wait_step() == WaitResult::Stopped) {
                return;
            }
            // UuidGot（顶层 uuid 未取得前为空）
            emit(AsstMsg::ConnectionInfo, {
                                              { "uuid", "" },
                                              { "what", "UuidGot" },
                                              { "why", "" },
                                              { "details", details_with_uuid },
                                          });
        }
        if (wait_step() == WaitResult::Stopped) {
            return;
        }
        if (fail) {
            emit(AsstMsg::ConnectionInfo, {
                                              { "uuid", "" },
                                              { "what", "ConnectFailed" },
                                              { "why", "stub simulated failure" },
                                              { "details", details },
                                          });
        } else {
            emit(AsstMsg::ConnectionInfo, {
                                              { "uuid", "STUB-DEVICE" },
                                              { "what", "Connected" },
                                              { "why", "" },
                                              { "details", details_with_uuid },
                                          });
        }
        if (wait_step() == WaitResult::Stopped) {
            return;
        }
        // AsyncCallInfo（Assistant.cpp:854：what=调用类型，async_call_id 关联，details.ret 判定）
        const auto cost = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - begin);
        emit(AsstMsg::AsyncCallInfo, {
                                         { "uuid", fail ? "" : "STUB-DEVICE" },
                                         { "what", "Connect" },
                                         { "async_call_id", job.connect_id },
                                         { "details", { { "ret", !fail }, { "cost", cost.count() } } },
                                     });
        {
            std::lock_guard lock(mutex);
            connected_ = !fail;
        }
    }

    // 任务回放：逐链 TaskChainStart → 3x(SubTaskStart/Completed) → TaskChainCompleted，
    // 全链毕 AllTasksCompleted(finished_tasks)；stop → SubTaskStopped + TaskChainStopped，
    // 不发 AllTasksCompleted（Assistant.cpp:707-744 语义）。
    // 逐链从队列取任务（锁内快取）——运行中 append 的任务自然排在后续执行。
    void replay_tasks()
    {
        std::vector<TaskId> finished;
        std::string last_type;
        TaskId last_id = kInvalidTaskId;
        bool user_stopped = false;
        bool shutdown = false;
        bool all_done = false;

        for (;;) {
            PendingTask task;
            {
                std::lock_guard lock(mutex);
                if (tasks.empty()) {
                    break;
                }
                task = std::move(tasks.front());
                tasks.erase(tasks.begin());
            }

            emit(AsstMsg::TaskChainStart, {
                                              { "taskchain", task.type },
                                              { "taskid", task.id },
                                              { "uuid", "STUB-DEVICE" },
                                          });

            for (int step = 1; step <= kSubTaskSteps; ++step) {
                const std::string subtask = task.type + "-step-" + std::to_string(step);
                const nlohmann::json subtask_info = {
                    { "what", subtask },
                    { "taskchain", task.type },
                    { "taskid", task.id },
                    { "class", "StubTask" },
                    { "subtask", subtask },
                    { "details", nlohmann::json::object() },
                    { "uuid", "STUB-DEVICE" },
                };
                emit(AsstMsg::SubTaskStart, subtask_info);
                const WaitResult wait = wait_step();
                if (wait == WaitResult::Stopped) {
                    shutdown = true;
                    break;
                }
                if (wait == WaitResult::Cancelled) {
                    emit(AsstMsg::SubTaskStopped, subtask_info);
                    emit(AsstMsg::TaskChainStopped, {
                                                        { "taskchain", task.type },
                                                        { "taskid", task.id },
                                                        { "uuid", "STUB-DEVICE" },
                                                    });
                    user_stopped = true;
                    break;
                }
                emit(AsstMsg::SubTaskCompleted, subtask_info);
            }
            if (shutdown || user_stopped) {
                break;
            }

            emit(AsstMsg::TaskChainCompleted, {
                                                  { "taskchain", task.type },
                                                  { "taskid", task.id },
                                                  { "uuid", "STUB-DEVICE" },
                                              });
            finished.push_back(task.id);
            last_type = task.type;
            last_id = task.id;

            // 队列已空 → AllTasksCompleted（core :731 的检查先于 :738 链间等待，
            // 对齐此顺序：末链完成即判定收尾，不再进入链间等待）
            {
                std::lock_guard lock(mutex);
                all_done = tasks.empty();
            }
            if (all_done) {
                break;
            }

            // 链间等待：stop 在此处到达 → 刚完成的链补发 TaskChainStopped（core :742-744 同款）
            const WaitResult wait = wait_step();
            if (wait == WaitResult::Stopped) {
                shutdown = true;
                break;
            }
            if (wait == WaitResult::Cancelled) {
                emit(AsstMsg::TaskChainStopped, {
                                                    { "taskchain", task.type },
                                                    { "taskid", task.id },
                                                    { "uuid", "STUB-DEVICE" },
                                                });
                user_stopped = true;
                break;
            }
        }

        if (all_done && !shutdown && !user_stopped) {
            // 自然完成：AllTasksCompleted（Assistant.cpp:731：末链名 + finished_tasks）
            emit(AsstMsg::AllTasksCompleted, {
                                                 { "taskchain", last_type },
                                                 { "taskid", last_id },
                                                 { "finished_tasks", finished },
                                                 { "uuid", "STUB-DEVICE" },
                                             });
        }

        {
            std::lock_guard lock(mutex);
            if (user_stopped) {
                tasks.clear(); // stop 丢弃剩余待跑链（core 同款）
            }
            running_ = false;
            cancel_requested = false;
        }
    }

    void run()
    {
        for (;;) {
            Job job;
            {
                std::unique_lock lock(mutex);
                cv.wait(lock, [&] { return thread_stop || has_job; });
                if (thread_stop) {
                    return;
                }
                job = std::move(pending_job);
                has_job = false;
            }
            if (job.kind == Job::Kind::Connect) {
                replay_connect(job);
            } else {
                replay_tasks();
            }
        }
    }
};

// ---- 生命周期 ----

CoreStub::CoreStub(CoreCallbacks callbacks, StubConfig config)
    : impl_(std::make_unique<Impl>(std::move(callbacks), config))
{
}

CoreStub::~CoreStub()
{
    {
        std::lock_guard lock(impl_->mutex);
        impl_->thread_stop = true;
    }
    impl_->cv.notify_all();
    if (impl_->worker.joinable()) {
        impl_->worker.join();
    }
}

// ---- MaaCoreAdapter ----

CoreLoadResult CoreStub::load(const CorePaths&)
{
    // Stub 不消费路径（Native 轮才真实装载：dlopen + SetUserDir + LoadResource）
    std::lock_guard lock(impl_->mutex);
    impl_->loaded = true;
    return CoreLoadResult::success();
}

std::string CoreStub::version() const
{
    return "stub"; // /api/status 的 core_version 据此如实上报，core_mode 另有区分
}

bool CoreStub::connected() const
{
    std::lock_guard lock(impl_->mutex);
    return impl_->connected_;
}

bool CoreStub::running() const
{
    std::lock_guard lock(impl_->mutex);
    return impl_->running_;
}

AsyncCallId CoreStub::async_connect(const ConnectParams& params)
{
    std::lock_guard lock(impl_->mutex);
    if (!impl_->loaded) {
        return kInvalidAsyncCallId; // 对齐 Native：实例未建立即提交失败
    }
    const AsyncCallId id = impl_->next_call_id++;
    impl_->pending_job = Impl::Job { Impl::Job::Kind::Connect, params, id };
    impl_->has_job = true;
    impl_->connected_ = false; // 重连语义：连接进行中视作未连接
    impl_->cv.notify_all();
    return id;
}

bool CoreStub::set_instance_option(InstanceOptionKey key, std::string_view value)
{
    std::lock_guard lock(impl_->mutex);
    if (!impl_->loaded) {
        return false; // 对齐 Native：无实例即拒绝（handle 是 AsstSetInstanceOption 的必要参数）
    }
    switch (key) {
    case InstanceOptionKey::TouchMode:
        if (!is_valid_touch_mode(value)) {
            return false;
        }
        return true; // Stub 仅校验值域（MVP 无行为差异；Native 透传 AsstSetInstanceOption）
    case InstanceOptionKey::ClientType:
        return true; // 渠道字符串任意（空 = 未设置，core 仅 Androws/WSA 依赖该值）
    default:
        return false; // 未识别键（对齐 core：AsstSetInstanceOption 未知键失败）
    }
}

bool CoreStub::set_connection_extras(std::string_view name, const nlohmann::json& extras)
{
    std::lock_guard lock(impl_->mutex);
    // 校验对齐 Native（装载前置 + 非空 name + 对象 extras）；MVP 回放无行为差异
    return impl_->loaded && !name.empty() && extras.is_object();
}

TaskId CoreStub::append_task(std::string_view type, const nlohmann::json& params)
{
    std::lock_guard lock(impl_->mutex);
    if (!impl_->loaded || !is_known_task_type(type)) {
        return kInvalidTaskId;
    }
    impl_->tasks.push_back(Impl::PendingTask { impl_->next_task_id, std::string(type), params });
    return impl_->next_task_id++;
}

bool CoreStub::set_task_params(TaskId id, const nlohmann::json&)
{
    std::lock_guard lock(impl_->mutex);
    // 待跑任务可改参（回放快照在取链时生效）；已跑过的 id 拒绝
    for (auto& task : impl_->tasks) {
        if (task.id == id) {
            return true; // 参数内容对回放无行为影响，MVP 不深拷贝更新（M3 tasks 层消费）
        }
    }
    return false;
}

bool CoreStub::start()
{
    std::lock_guard lock(impl_->mutex);
    if (!impl_->loaded || !impl_->connected_ || impl_->running_ || impl_->tasks.empty()) {
        return false;
    }
    impl_->running_ = true; // 同步置位：start() 返回后 running() 立即为真
    impl_->pending_job = Impl::Job { Impl::Job::Kind::Replay, { }, kInvalidAsyncCallId };
    impl_->has_job = true;
    impl_->cv.notify_all();
    return true;
}

bool CoreStub::stop()
{
    std::lock_guard lock(impl_->mutex);
    if (!impl_->running_) {
        return false;
    }
    impl_->cancel_requested = true;
    impl_->cv.notify_all();
    return true; // 异步语义（同 AsstStop）：生效以 TaskChainStopped 事件为准
}

std::optional<std::vector<std::uint8_t>> CoreStub::screencap()
{
    std::lock_guard lock(impl_->mutex);
    if (!impl_->connected_) {
        return std::nullopt; // 对齐 core：无连接即无截图
    }
    return std::vector<std::uint8_t>(std::begin(kStubPng), std::end(kStubPng));
}

} // namespace maaweb::webui::core
