#include "bus/event_bus.h"
#include "bus/event_normalizer.h"
#include "config/config_store.h"
#include "schedule/records.h"
#include "tasks/queue_control.h"
#include "tasks/record_writer.h"
#include "tasks/task_run_tracker.h"
#include "test_util.h"

#include <doctest/doctest.h>

#include <atomic>
#include <chrono>
#include <functional>
#include <semaphore>

namespace {

using namespace std::chrono;
using namespace maaweb::webui;
using core::AsstMsg;
using Json = nlohmann::json;
using schedule::task_records;

constexpr sys_time<milliseconds> february = sys_days { 2027y / February / 1 } - 4h;
constexpr auto boundary = february.time_since_epoch().count();

bus::RawEvent raw(AsstMsg msg, const char* chain, int id, const char* node = nullptr)
{
    Json data = { { "taskchain", chain }, { "taskid", id } };
    if (node) {
        data["subtask"] = "ProcessTask";
        data["details"] = { { "task", node } };
    }
    return { static_cast<core::AsstMsgId>(msg), data.dump() };
}

struct Run {
    maaweb::test::TempDir tmp;
    const std::filesystem::path file = tmp.path / "maaweb.json";
    config::ConfigStore store { file };
    tasks::TaskRunTracker tracker;
    std::atomic<std::int64_t> now { boundary - 1 };
    bus::EventNormalizer normalize { std::bind_front(&tasks::TaskRunTracker::observe, &tracker),
        [this] { return now.load(); } };

    explicit Run(const char* client = "Official")
    {
        REQUIRE(store.load_and_init().ok);
        auto doc = store.document();
        doc["game"]["client_type"] = client;
        doc["task_queue"] = Json::parse(R"([
            {"type":"Mall"},{"type":"Mall","enabled":false},{"type":"Award"}
        ])");
        REQUIRE(tasks::ConfigUpdate(doc).apply(store).ok);
        begin();
    }

    void begin(bool tool = false, int first = 1)
    {
        const auto [doc, ids] = store.snapshot_for_start();
        std::vector<tasks::ActiveTaskInfo> active;
        for (std::size_t i = 0; i < ids.size(); ++i) {
            active.push_back({ i, doc["task_queue"][i]["type"].get<std::string>(), first++ });
            active.back().record_ids = ids[i];
        }
        tracker.register_active_tasks(std::move(active), tool, config::doc_client_type(doc));
    }

    void emit(tasks::RecordWriter& writer, AsstMsg msg, const char* chain, int id, const char* node = nullptr)
    {
        const auto out = normalize(raw(msg, chain, id, node));
        REQUIRE(out.kind == bus::NormalizeKind::Event);
        writer.on_event(out.event.type, out.event.payload);
    }

    Json records(std::size_t index) const { return task_records(store.document()["task_queue"][index]); }
};

TEST_CASE("执行记录：仅接受当前非工具轮次正在执行的匹配链，停止前完成的子项仍写回")
{
    Run h;
    tasks::RecordWriter writer(h.store, h.tracker);
    const auto before = h.store.document();
    const auto visit = [&](int id) { h.emit(writer, AsstMsg::SubTaskCompleted, "Mall", id, "VisitNextBlack"); };
    visit(1); // pending
    h.emit(writer, AsstMsg::TaskChainStart, "Mall", 1);
    for (int id : { -1, 0, 2, 3, 99 })
        visit(id);
    h.emit(writer, AsstMsg::SubTaskCompleted, "Award", 1, "MonthlyRedTicketCompleted");
    h.emit(writer, AsstMsg::TaskChainCompleted, "Mall", 1);
    visit(1);
    h.emit(writer, AsstMsg::TaskChainStart, "Award", 3);
    h.emit(writer, AsstMsg::SubTaskCompleted, "Award", 3, "MonthlyGreenTicketUnderfunded");
    h.emit(writer, AsstMsg::SubTaskCompleted, "Award", 3, "MonthlyYellowTicketBalanceUnrecognized");
    h.emit(writer, AsstMsg::TaskChainCompleted, "Award", 3);
    h.emit(writer, AsstMsg::AllTasksCompleted, "Award", 3);
    h.begin(true);
    h.emit(writer, AsstMsg::TaskChainStart, "Mall", 1);
    visit(1);
    h.begin(false, 4);
    h.emit(writer, AsstMsg::TaskChainStart, "Mall", 5);
    visit(1);
    visit(2);
    writer.flush();
    CHECK(h.store.document() == before);

    visit(5);
    visit(5);
    h.emit(writer, AsstMsg::TaskChainStopped, "Mall", 5);
    h.emit(writer, AsstMsg::SubTaskCompleted, "Mall", 5, "StageDrops-Stars-Adverse");
    writer.flush();
    CHECK(h.records(0).empty());
    CHECK(h.records(1) == Json { { "visit_friends", schedule::make_record(schedule::RecordPeriod::Day, boundary - 1, "Official") } });
    CHECK(h.records(2).empty());
    CHECK(Json::parse(maaweb::test::read_text(h.file)) == h.store.document());
}

TEST_CASE("执行记录：按本轮客户端和事件时间计算游戏日及游戏月")
{
    const char* client = "Official";
    auto reset = boundary;
    SUBCASE("国服 04:00") { }
    SUBCASE("美服比国服晚 15 小时换日")
    {
        client = "YoStarEN";
        reset += duration_cast<milliseconds>(15h).count();
    }
    Run h(client);
    tasks::RecordWriter writer(h.store, h.tracker);
    h.now = reset - 1;
    h.emit(writer, AsstMsg::TaskChainStart, "Mall", 1);
    h.emit(writer, AsstMsg::SubTaskCompleted, "Mall", 1, "StageDrops-Stars-Adverse");
    h.now = reset;
    h.emit(writer, AsstMsg::SubTaskCompleted, "Mall", 1, "VisitLimited");
    h.emit(writer, AsstMsg::TaskChainCompleted, "Mall", 1);
    h.begin();
    h.now = reset - 1;
    h.emit(writer, AsstMsg::TaskChainStart, "Award", 3);
    h.emit(writer, AsstMsg::SubTaskCompleted, "Award", 3, "MonthlyGreenTicketCompleted");
    h.now = reset;
    h.emit(writer, AsstMsg::SubTaskCompleted, "Award", 3, "MonthlyYellowTicketCompleted");
    writer.flush();
    CHECK(h.records(0)["credit_fight"]["yj_day"] == "2027-01-31");
    CHECK(h.records(0)["visit_friends"]["yj_day"] == "2027-02-01");
    CHECK(h.records(2)["green"]["yj_month"] == "2027-01");
    CHECK(h.records(2)["yellow"]["yj_month"] == "2027-02");
    CHECK(h.records(2)["yellow"]["client_type"] == client);
}

TEST_CASE("执行记录：慢写不阻塞总线，排空后按原时间合并待写批次并跟随重排")
{
    Run h;
    std::binary_semaphore writing(0), resume(0), drained(0);
    std::vector<Json> patches;
    {
        tasks::RecordWriter writer(h.tracker, [&](const tasks::RecordTarget& target, Json patch) {
            if (patches.empty()) {
                writing.release();
                if (!resume.try_acquire_for(5s))
                    return;
            }
            patches.push_back(patch);
            h.store.apply_task_records(target.index, std::move(patch), target.ids);
        });
        bus::EventBus event_bus({ }, nullptr, h.normalize);
        event_bus.add_listener(std::bind_front(&tasks::RecordWriter::on_event, &writer));
        event_bus.add_listener([&](const std::string& type, const Json&) {
            if (type == "completed")
                drained.release();
        });
        event_bus.start();
        const auto send = [&](bus::RawEvent event) { event_bus.publish_raw(event.msg, event.details); };
        send(raw(AsstMsg::TaskChainStart, "Mall", 1));
        send(raw(AsstMsg::SubTaskCompleted, "Mall", 1, "VisitLimited"));
        REQUIRE(writing.try_acquire_for(2s));
        send(raw(AsstMsg::TaskChainCompleted, "Mall", 1));
        send(raw(AsstMsg::TaskChainStart, "Award", 3));
        for (const auto* node : { "MonthlyGreenTicketCompleted", "MonthlyRedTicketCompleted",
                 "MonthlyRedTicketCompleted" })
            send(raw(AsstMsg::SubTaskCompleted, "Award", 3, node));
        send(raw(AsstMsg::TaskChainCompleted, "Award", 3));
        send(raw(AsstMsg::AllTasksCompleted, "Award", 3));
        REQUIRE(drained.try_acquire_for(2s));
        event_bus.request_stop_and_drain();
        h.now = boundary;
        const auto old = h.store.document().at("task_queue");
        const Json sources = { 1, nullptr, 0, 2 };
        REQUIRE(h.store.apply_task_queue(Json::array({ old[1], old[0], old[0], old[2] }), &sources).ok);
        CHECK(h.records(2).empty());
        resume.release();
        // 不调用 flush，析构须处理完在途和待写的两批。
    }
    REQUIRE(patches.size() == 2);
    CHECK(patches[1].size() == 2);
    CHECK(h.records(0).empty());
    CHECK(h.records(1).empty());
    CHECK(h.records(2)["visit_friends"]["yj_day"] == "2027-01-31");
    CHECK(h.records(3)["green"]["yj_month"] == "2027-01");
    CHECK(h.records(3)["red"]["at_ms"] == boundary - 1);
}

TEST_CASE("执行记录：写盘失败释放等待者，后续批次仍可保存")
{
    Run h;
    tasks::RecordWriter writer(h.store, h.tracker);
    h.emit(writer, AsstMsg::TaskChainStart, "Mall", 1);
    const auto previous = h.tmp.path / "previous.json";
    std::filesystem::rename(h.file, previous);
    std::filesystem::create_directory(h.file);
    h.emit(writer, AsstMsg::SubTaskCompleted, "Mall", 1, "VisitLimited");
    writer.flush();
    CHECK(h.records(0).empty());
    std::filesystem::remove(h.file);
    std::filesystem::rename(previous, h.file);
    h.emit(writer, AsstMsg::SubTaskCompleted, "Mall", 1, "StageDrops-Stars-3");
    writer.flush();
    CHECK(h.records(0).size() == 1);
    CHECK(h.records(0).contains("credit_fight"));
}

} // namespace
