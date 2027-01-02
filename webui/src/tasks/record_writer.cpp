#include "tasks/record_writer.h"

#include "config/config_store.h"
#include "schedule/records.h"
#include "tasks/task_run_tracker.h"

#include <spdlog/spdlog.h>

#include <condition_variable>
#include <map>
#include <mutex>
#include <thread>
#include <utility>

namespace maaweb::webui::tasks {
using Json = nlohmann::json;

namespace {

    // 只消费归一化器确认的成功节点。警告和整链完成不代表商店兑换成功。
    std::string_view record_name(const Json& chain, const Json& kind)
    {
        if (chain == "Mall") {
            if (kind == "credit_fight_completed")
                return "credit_fight";
            if (kind == "visit_completed")
                return "visit_friends";
        } else if (chain == "Award") {
            if (kind == "award_monthly_green_completed")
                return "green";
            if (kind == "award_monthly_yellow_completed")
                return "yellow";
            if (kind == "award_monthly_red_completed")
                return "red";
        }
        return { };
    }

} // namespace

struct RecordWriter::Impl {
    // 同一目标的多个子项共用一次原子提交。键名均为 record_name 返回的静态字符串。
    using Batch = std::map<RecordTarget, std::map<std::string_view, std::int64_t>>;

    const TaskRunTracker& tracker;
    Commit commit;
    std::mutex mutex;
    std::condition_variable_any ready;
    std::condition_variable done;
    Batch pending;
    std::uint64_t submitted = 0;
    std::uint64_t completed = 0;
    std::jthread worker;

    Impl(const TaskRunTracker& tracker, Commit commit)
        : tracker(tracker)
        , commit(std::move(commit))
        , worker([this](const std::stop_token& stop) { run(stop); })
    {
    }

    void run(const std::stop_token& stop)
    {
        for (;;) {
            Batch batch;
            std::uint64_t sequence;
            {
                std::unique_lock lock(mutex);
                // 请求停机时仍优先取走剩余批次。
                if (!ready.wait(lock, stop, [this] { return !pending.empty(); }))
                    return;
                batch.swap(pending);
                sequence = submitted;
            }
            for (const auto& [target, times] : batch) {
                try {
                    const auto period = target.type == "Mall" ? schedule::RecordPeriod::Day
                                                              : schedule::RecordPeriod::Month;
                    auto patch = Json::object();
                    for (const auto& [name, ts] : times)
                        patch[name] = schedule::make_record(period, ts, target.client_type);
                    commit(target, std::move(patch));
                } catch (...) {
                    spdlog::error("任务执行记录写回异常: index={} type={}", target.index, target.type);
                }
            }
            {
                std::lock_guard lock(mutex);
                completed = sequence;
            }
            done.notify_all();
        }
    }
};

RecordWriter::RecordWriter(config::ConfigStore& store, const TaskRunTracker& tracker)
    : RecordWriter(tracker, [&store](const RecordTarget& target, Json patch) {
        // 配置锁内区分目标失效与写盘失败，后者由 ConfigStore 记录错误。
        store.apply_task_records(target.index, std::move(patch), target.ids);
    })
{
}

RecordWriter::RecordWriter(const TaskRunTracker& tracker, Commit commit)
    : impl_(std::make_unique<Impl>(tracker, std::move(commit)))
{
}

RecordWriter::~RecordWriter() = default;

void RecordWriter::on_event(std::string_view type, const Json& payload)
{
    if (type != "subtask" || !payload.contains("task_chain") || !payload.contains("kind"))
        return;
    const auto& chain = payload.at("task_chain");
    const auto name = record_name(chain, payload.at("kind"));
    if (name.empty())
        return;
    const auto source = payload.find("source");
    const auto id = payload.find("task_id");
    const auto ts = payload.find("ts");
    if (source == payload.end() || !source->contains("msg") || source->at("msg") != "SubTaskCompleted"
        || !source->contains("subtask") || source->at("subtask") != "ProcessTask"
        || id == payload.end() || !id->is_number_integer()
        || ts == payload.end() || !ts->is_number_integer() || ts->get<std::int64_t>() < 0)
        return;
    auto target = impl_->tracker.record_target(id->get<std::int64_t>(), chain.get_ref<const std::string&>());
    if (!target)
        return;
    {
        std::lock_guard lock(impl_->mutex);
        impl_->pending[std::move(*target)][name] = ts->get<std::int64_t>();
        ++impl_->submitted;
    }
    impl_->ready.notify_one();
}

void RecordWriter::flush()
{
    std::unique_lock lock(impl_->mutex);
    const auto sequence = impl_->submitted;
    impl_->done.wait(lock, [&] { return impl_->completed >= sequence; });
}

} // namespace maaweb::webui::tasks
