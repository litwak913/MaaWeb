#include "core/core_stub.h"
#include "core/task_contract.h"
#include "schedule/records.h"

#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <condition_variable>
#include <deque>
#include <iterator>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace maaweb::webui::core {

namespace {

    // 参考 Assistant::set_instance_option；Stub 不区分平台和构建选项。
    bool is_valid_touch_mode(std::string_view value)
    {
        return value == "minitouch" || value == "maatouch" || value == "adb" || value == "MumuExtras"
            || value == "WsaExtras" || value == "ModAvdExtras" || value == "MaaFw" || value == "MacPlayTools"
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

    // 待回放作业（单 worker 按 FIFO 队列串行消费，对齐 Native m_call_queue）
    struct Job {
        enum class Kind {
            Connect,
            Replay,
        } kind = Kind::Connect;
        ConnectParams connect_params;
        AsyncCallId connect_id = kInvalidAsyncCallId;
        // 提交时 running_ 为真则锁存拒绝：对齐 Native call_proc 并发执行 ctrl_connect
        // 时因 !m_thread_idle 回 ret=false（Stub 连接与任务共用单 worker，轮到时任务已结束）
        bool reject_connect = false;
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
    std::deque<Job> jobs;
    std::vector<PendingTask> tasks;
    TaskId active_task_id = kInvalidTaskId;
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

    struct ScriptEvent {
        AsstMsg msg;
        nlohmann::json details;
    };

    nlohmann::json stub_envelope(const PendingTask& task, const char* class_name,
        const char* subtask, const nlohmann::json& details) const
    {
        return nlohmann::json {
            { "taskchain", task.type },
            { "taskid", task.id },
            { "uuid", "STUB-DEVICE" },
            { "class", class_name },
            { "subtask", subtask },
            { "details", details },
        };
    }

    nlohmann::json process_task_info(const PendingTask& task, const char* task_name,
        int exec_times = 1) const
    {
        return stub_envelope(task, "ProcessTask", "ProcessTask",
            {
                { "task", task_name },
                { "exec_times", exec_times },
                { "max_times", -1 },
                { "action", "Click" },
                { "algorithm", "Match" },
            });
    }

    nlohmann::json extra_info(const PendingTask& task, const char* subtask, const char* what,
        const nlohmann::json& details) const
    {
        nlohmann::json info = stub_envelope(task, "StubTask", subtask, details);
        info["what"] = what;
        return info;
    }

    // 六条验收链回放贴近真 core 的精选事件；其余类型走通用步骤 + core_event 兜底
    std::vector<ScriptEvent> build_task_script(const PendingTask& task) const
    {
        std::vector<ScriptEvent> script;
        const auto add_subtask = [&](const char* task_name) {
            const auto info = process_task_info(task, task_name);
            script.push_back({ AsstMsg::SubTaskStart, info });
            script.push_back({ AsstMsg::SubTaskCompleted, info });
        };

        if (task.type == "StartUp") {
            add_subtask("StartAtHome");
        } else if (task.type == "Depot") {
            add_subtask("DepotBegin");
            for (bool done : { false, true }) {
                const auto data = done ? R"({"30012":128,"30013":42,"4001":1536000,"4006":50})"
                                       : R"({"30012":128,"30013":42})";
                script.push_back({ AsstMsg::SubTaskExtraInfo,
                    extra_info(task, "DepotRecognitionTask", "DepotInfo",
                        { { "done", done }, { "data", data } }) });
            }
        } else if (task.type == "Fight") {
            const auto start_button = process_task_info(task, "StartButton2", 1);
            script.push_back({ AsstMsg::SubTaskStart, start_button });
            script.push_back({ AsstMsg::SubTaskExtraInfo,
                extra_info(task, "FightTimesTask", "SanityBeforeStage",
                    {
                        { "current_sanity", 120 },
                        { "max_sanity", 135 },
                        { "report_time", "2026-01-01 00:00:00" },
                    }) });
            script.push_back({ AsstMsg::SubTaskExtraInfo,
                extra_info(task, "FightTimesTask", "FightTimes",
                    {
                        { "times_finished", 1 },
                        { "series", 1 },
                        { "sanity_cost", 6 },
                    }) });
            std::string stage_code = "1-7";
            const auto stage_it = task.params.find("stage");
            if (stage_it != task.params.end() && stage_it->is_string()
                && !stage_it->get_ref<const std::string&>().empty()) {
                stage_code = stage_it->get<std::string>();
            }
            script.push_back({ AsstMsg::SubTaskExtraInfo,
                extra_info(task, "StageDropsTask", "StageDrops",
                    {
                        { "stars", 3 },
                        { "cur_times", 1 },
                        { "stats",
                            nlohmann::json::array({
                                { { "itemId", "30012" }, { "itemName", "固源岩" },
                                    { "quantity", 1 }, { "addQuantity", 1 } },
                                { { "itemId", "4001" }, { "itemName", "龙门币" },
                                    { "quantity", 72 }, { "addQuantity", 72 } },
                            }) },
                        { "drops", nlohmann::json::array() },
                        { "stage", { { "stageCode", stage_code } } },
                    }) });
            script.push_back({ AsstMsg::SubTaskCompleted, start_button });
        } else if (task.type == "Award") {
            add_subtask("AwardBegin");
            // 对齐 AwardTask::set_params，每家商店只需一个购买项开启。
            const auto enabled = [&](const char* key) {
                return task.params.contains(key) && task.params.at(key) == true;
            };
            using enum StubConfig::Exchange;
            if (std::ranges::any_of(schedule::kGreenTicketTargets, enabled))
                add_subtask(config.green == Completed ? "MonthlyGreenTicketCompleted"
                                                      : "MonthlyGreenTicketUnderfunded");
            if (std::ranges::any_of(schedule::kYellowTicketTargets, enabled)) {
                if (config.yellow_balance_unrecognized)
                    add_subtask("MonthlyYellowTicketBalanceUnrecognized");
                else
                    add_subtask(config.yellow == Completed ? "MonthlyYellowTicketCompleted"
                                                           : "MonthlyYellowTicketUnderfunded");
            }
            if (enabled("red_ticket_module_data_block"))
                add_subtask(config.red == Completed ? "MonthlyRedTicketCompleted"
                                                    : "MonthlyRedTicketUnderfunded");
        } else if (task.type == "Mall") {
            if (!task.params.contains("visit_friends") || task.params.at("visit_friends") == true)
                add_subtask("VisitLimited");
            if (task.params.contains("credit_fight") && task.params.at("credit_fight") == true)
                add_subtask("StageDrops-Stars-3");
            script.push_back({ AsstMsg::SubTaskExtraInfo,
                extra_info(task, "CreditShoppingTask", "CreditFullOnlyBuyDiscount",
                    { { "credit", 300 } }) });
        } else if (task.type == "Infrast") {
            const auto infrast = process_task_info(task, "UnlockClues", 1);
            script.push_back({ AsstMsg::SubTaskStart, infrast });
            script.push_back({ AsstMsg::SubTaskExtraInfo,
                extra_info(task, "InfrastProductionTask", "EnterFacility",
                    { { "facility", "Trade" }, { "index", 0 } }) });
            script.push_back({ AsstMsg::SubTaskExtraInfo,
                extra_info(task, "InfrastProductionTask", "ProductChanged",
                    { { "facility", "Trade" }, { "index", 0 } }) });
            script.push_back({ AsstMsg::SubTaskExtraInfo,
                extra_info(task, "InfrastRewardRecycleProductTaskPlugin", "InfrastRecycleProduct",
                    { { "drops",
                        nlohmann::json::array({ {
                            { "itemId", "30012" },
                            { "itemName", "固源岩" },
                            { "quantity", 1 },
                        } }) } }) });
            script.push_back({ AsstMsg::SubTaskCompleted, infrast });
        } else if (task.type == "Recruit") {
            using Json = nlohmann::json;
            const auto confirm = task.params.find("confirm");
            const bool calc = confirm != task.params.end() && confirm->is_array()
                && std::find(confirm->begin(), confirm->end(), -1) != confirm->end();
            const auto recruit = process_task_info(task, "RecruitConfirm", 1);
            if (!calc)
                script.push_back({ AsstMsg::SubTaskStart, recruit });
            Json details = { { "tags", { "近战位", "治疗", "防护", "输出", "费用回复" } } };
            script.push_back({ AsstMsg::SubTaskExtraInfo,
                extra_info(task, "AutoRecruitTask", "RecruitTagsDetected", details) });
            details["level"] = 4;
            details["result"] = Json::parse(R"([
                {"tags":["近战位","治疗"],"level":4,"opers":[
                    {"id":"char_196_sunbr","name":"古米","level":4}]},
                {"tags":["费用回复"],"level":3,"opers":[
                    {"id":"char_123_fang","name":"芬","level":3}]}
            ])");
            script.push_back({ AsstMsg::SubTaskExtraInfo,
                extra_info(task, "AutoRecruitTask", "RecruitResult", details) });
            if (!calc)
                script.push_back({ AsstMsg::SubTaskCompleted, recruit });
        } else if (task.type == "OperBox") {
            add_subtask("OperBoxBegin");
            auto own = nlohmann::json::parse(R"([
                {"id":"char_002_amiya","name":"阿米娅","own":true,"level":80,"elite":2,"potential":6,"rarity":5},
                {"id":"char_123_fang","name":"芬","own":true,"level":55,"elite":1,"potential":4,"rarity":3}
            ])");
            for (bool done : { false, true }) {
                script.push_back({ AsstMsg::SubTaskExtraInfo,
                    extra_info(task, "OperBoxRecognitionTask", "OperBoxInfo",
                        { { "done", done }, { "own_opers", done ? own : nlohmann::json::array({ own.front() }) } }) });
            }
        } else if (task.type == "Copilot" || task.type == "ParadoxCopilot" || task.type == "SSSCopilot") {
            for (const auto* action : { "Deploy", "UseSkill", "Retreat" }) {
                script.push_back({ AsstMsg::SubTaskExtraInfo,
                    extra_info(task, "BattleProcessTask", "CopilotAction",
                        { { "action", action }, { "target", "芬" }, { "doc", "" }, { "doc_color", "" },
                            { "elapsed_time", script.size() } }) });
            }
        } else {
            const auto generic = process_task_info(task, "StubGenericStep", 1);
            script.push_back({ AsstMsg::SubTaskStart, generic });
            script.push_back({ AsstMsg::SubTaskExtraInfo,
                extra_info(task, "StubTask", "StubStep", { { "step", 1 } }) });
            script.push_back({ AsstMsg::SubTaskCompleted, generic });
        }
        return script;
    }

    // 连接回放：UuidGot → Connected → AsyncCallInfo(ret)；失败路径 __fail__：
    // ConnectFailed → AsyncCallInfo(ret=false)
    void replay_connect(const Job& job)
    {
        if (job.reject_connect) {
            // 运行中受理的连接：异步回 AsyncCallInfo(ret=false)，不改连接态
            emit(AsstMsg::AsyncCallInfo, {
                                             { "uuid", "STUB-DEVICE" },
                                             { "what", "Connect" },
                                             { "async_call_id", job.connect_id },
                                             { "details", { { "ret", false }, { "cost", 0 } } },
                                         });
            spdlog::debug("Stub 任务运行中拒绝连接请求（异步回 ret=false）: call_id={}",
                job.connect_id);
            return;
        }
        {
            std::lock_guard lock(mutex);
            connected_ = false; // 本作业回放期间视作未连接
        }

        const auto begin = std::chrono::steady_clock::now();
        const bool fail = job.connect_params.address == kStubFailAddress;
        spdlog::debug("Stub 开始回放连接: address={} call_id={}{}", job.connect_params.address,
            job.connect_id, fail ? "（模拟失败）" : "");
        nlohmann::json details = {
            { "adb", job.connect_params.adb_path },
            { "address", job.connect_params.address },
            { "config", job.connect_params.config },
        };
        // 对齐 AdbController::connect：UuidGot 和 Connected 的 details 都带 uuid。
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
        // 对齐 Assistant::call_proc：按 async_call_id 关联，用 details.ret 判断成败。
        // connected_ 须先于回调更新（与 Native 回调前已建立连接一致），且发事件时不持锁
        const auto cost = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - begin);
        {
            std::lock_guard lock(mutex);
            connected_ = !fail;
        }
        emit(AsstMsg::AsyncCallInfo, {
                                         { "uuid", fail ? "" : "STUB-DEVICE" },
                                         { "what", "Connect" },
                                         { "async_call_id", job.connect_id },
                                         { "details", { { "ret", !fail }, { "cost", cost.count() } } },
                                     });
        spdlog::debug("Stub 连接回放结束: address={} connected={} cost={}ms",
            job.connect_params.address, !fail, cost.count());
    }

    // 对齐 Assistant::working_proc：逐链出队，只有自然完成才发 AllTasksCompleted。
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
                active_task_id = task.id;
            }

            spdlog::debug("Stub 回放任务链: type={} task_id={}", task.type, task.id);
            emit(AsstMsg::TaskChainStart, {
                                              { "taskchain", task.type },
                                              { "taskid", task.id },
                                              { "uuid", "STUB-DEVICE" },
                                          });

            const std::vector<ScriptEvent> script = build_task_script(task);
            for (const ScriptEvent& event : script) {
                emit(event.msg, event.details);
                const WaitResult wait = wait_step();
                if (wait == WaitResult::Stopped) {
                    shutdown = true;
                    break;
                }
                if (wait == WaitResult::Cancelled) {
                    if (event.msg == AsstMsg::SubTaskStart) {
                        emit(AsstMsg::SubTaskStopped, event.details);
                    }
                    emit(AsstMsg::TaskChainStopped, {
                                                        { "taskchain", task.type },
                                                        { "taskid", task.id },
                                                        { "uuid", "STUB-DEVICE" },
                                                    });
                    user_stopped = true;
                    break;
                }
            }
            if (shutdown || user_stopped) {
                break;
            }

            {
                std::lock_guard lock(mutex);
                active_task_id = kInvalidTaskId;
            }
            emit(AsstMsg::TaskChainCompleted, {
                                                  { "taskchain", task.type },
                                                  { "taskid", task.id },
                                                  { "uuid", "STUB-DEVICE" },
                                              });
            spdlog::debug("Stub 任务链完成: type={} task_id={}", task.type, task.id);
            finished.push_back(task.id);
            last_type = task.type;
            last_id = task.id;

            // 末链完成后直接收尾，跳过链间等待。
            {
                std::lock_guard lock(mutex);
                all_done = tasks.empty();
            }
            if (all_done) {
                break;
            }

            // 链间等待时收到 stop，给刚完成的链补发 TaskChainStopped。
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
            active_task_id = kInvalidTaskId;
            running_ = false;
            cancel_requested = false;
        }
        spdlog::debug("Stub 任务回放结束: 完成 {} 条，user_stopped={} shutdown={} all_done={}",
            finished.size(), user_stopped, shutdown, all_done);
    }

    void run()
    {
        for (;;) {
            Job job;
            {
                std::unique_lock lock(mutex);
                cv.wait(lock, [&] { return thread_stop || !jobs.empty(); });
                if (thread_stop) {
                    return;
                }
                job = std::move(jobs.front());
                jobs.pop_front();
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
    const bool running = impl_->running_;
    impl_->jobs.push_back(Impl::Job { Impl::Job::Kind::Connect, params, id, running });
    if (!running) {
        impl_->connected_ = false; // 重连语义：连接进行中视作未连接
    }
    impl_->cv.notify_all();
    spdlog::debug("Stub 受理连接请求: address={} call_id={}", params.address, id);
    return id;
}

bool CoreStub::disconnect()
{
    std::lock_guard lock(impl_->mutex);
    if (!impl_->loaded || impl_->running_ || !impl_->connected_) {
        spdlog::debug("Stub disconnect 拒绝: loaded={} running={} connected={}",
            impl_->loaded, impl_->running_, impl_->connected_);
        return false;
    }
    impl_->connected_ = false;
    impl_->tasks.clear();
    spdlog::debug("Stub 已断开连接");
    return true;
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
    const auto* object = normalize_params_object(params);
    std::lock_guard lock(impl_->mutex);
    if (!impl_->loaded || !object || std::ranges::find(kTaskTypes, type) == std::end(kTaskTypes)) {
        return kInvalidTaskId;
    }
    impl_->tasks.push_back(Impl::PendingTask { impl_->next_task_id, std::string(type), *object });
    return impl_->next_task_id++;
}

bool CoreStub::set_task_params(TaskId id, const nlohmann::json& params)
{
    const auto* object = normalize_params_object(params);
    std::lock_guard lock(impl_->mutex);
    if (!impl_->loaded || id <= kInvalidTaskId || !object) {
        return false;
    }
    if (id == impl_->active_task_id) {
        return true; // 出队时已固定当前链的回放参数
    }
    for (auto& task : impl_->tasks) {
        if (task.id == id) {
            task.params = *object;
            return true;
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
    impl_->jobs.push_back(Impl::Job { Impl::Job::Kind::Replay, { }, kInvalidAsyncCallId });
    impl_->cv.notify_all();
    spdlog::debug("Stub 受理启动请求: 待跑任务 {} 条", impl_->tasks.size());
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
    spdlog::debug("Stub 受理停止请求");
    return true; // 异步语义（同 AsstStop）：生效以 TaskChainStopped 事件为准
}

bool CoreStub::clear_tasks()
{
    std::lock_guard lock(impl_->mutex);
    if (!impl_->loaded || impl_->running_) {
        spdlog::debug("Stub clear_tasks 拒绝: loaded={} running={}", impl_->loaded,
            impl_->running_);
        return false;
    }
    spdlog::debug("Stub 清空待跑任务: {} 条", impl_->tasks.size());
    impl_->tasks.clear();
    return true;
}

std::optional<std::vector<std::uint8_t>> CoreStub::screencap(bool force_refresh)
{
    AsyncCallId call_id = kInvalidAsyncCallId;
    {
        std::lock_guard lock(impl_->mutex);
        if (!impl_->loaded || !impl_->connected_) {
            return std::nullopt; // 对齐 core：无连接即无截图
        }
        if (force_refresh) {
            call_id = impl_->next_call_id++;
        }
    }
    if (call_id > kInvalidAsyncCallId) {
        // 与 Native 的 AsstAsyncScreencap 对齐：强制刷新产生一次 AsyncCallInfo
        // （锁外投递，规则 3 的无锁投递路径；Stub 为同步回调）。
        impl_->emit(AsstMsg::AsyncCallInfo, {
                                                { "uuid", "STUB-DEVICE" },
                                                { "what", "Screencap" },
                                                { "async_call_id", call_id },
                                                { "details", { { "ret", true }, { "cost", 0 } } },
                                            });
    }
    return std::vector<std::uint8_t>(std::begin(kStubPng), std::end(kStubPng));
}

} // namespace maaweb::webui::core
