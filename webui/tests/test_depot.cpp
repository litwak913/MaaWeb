#include "recognition/recognition_store.h"
#include "tasks/task_run_tracker.h"
#include "test_util.h"

namespace {
using maaweb::test::TempDir;
using maaweb::webui::recognition::RecognitionStore;
using maaweb::webui::recognition::read_snapshot;
using maaweb::webui::tasks::TaskRunTracker;
using Json = nlohmann::json;

Json chain(const char* action)
{
    return { { "task_chain", "Depot" }, { "task_id", 42 }, { "action", action } };
}

Json result(const Json& data, bool done = true)
{
    return { { "task_chain", "Depot" }, { "task_id", 42 }, { "source", { { "what", "DepotInfo" } } },
        { "details", { { "done", done }, { "data", data } } } };
}

Json scan(const TempDir& tmp, Json data, const char* action = "completed", bool done = true,
    bool template_error = false)
{
    std::vector<Json> events;
    {
        RecognitionStore store(tmp.path, [&](const std::string&, const Json& e) { events.push_back(e); });
        Json start = chain("start");
        start["client_type"] = "Official";
        start["core_mode"] = "stub";
        store.on_event("task_chain", start);
        store.on_event("subtask", result(data, done));
        Json stale = result({ { "4001", 999 } });
        stale["task_id"] = 41;
        store.on_event("subtask", stale);
        if (template_error) {
            Json error = result(nullptr);
            error["source"]["what"] = "DepotTemplateLoadError";
            store.on_event("subtask", error);
        }
        store.on_event("task_chain", chain(action));
    }
    REQUIRE(events.size() == 2);
    CHECK(events.front().at("state") == "progress");
    return events.back();
}
} // namespace

TEST_CASE("仓库：只提交成功链最终结果，按客户端、core 模式隔离，失败时保留旧快照")
{
    TempDir tmp;
    const auto snapshot = [&] { return read_snapshot(tmp.path, "Official", "stub"); };
    CHECK(snapshot().at("available") == false);
    auto saved = scan(tmp, R"({"30012":128,"4001":0,"bad":-1,"other":1.5})");
    CHECK(saved.at("state") == "saved");
    CHECK(saved.at("count") == 2);
    const Json original = snapshot();
    CHECK(original.at("available") == true);
    CHECK(original.at("items") == Json::parse(R"({"30012":128,"4001":0})"));
    CHECK(original.at("synced_at").get<std::string>().ends_with('Z'));
    CHECK(read_snapshot(tmp.path, "Official", "native").at("available") == false);
    CHECK(read_snapshot(tmp.path, "Bilibili", "stub").at("available") == false);
    const Json changed = { { "30012", 8 } };
    CHECK(scan(tmp, changed, "stopped").at("state") == "stopped");
    CHECK(scan(tmp, changed, "error").at("code") == "depot_failed");
    CHECK(scan(tmp, changed, "completed", false).at("code") == "depot_empty");
    CHECK(scan(tmp, changed, "completed", true, true).at("code") == "depot_template_error");
    CHECK(scan(tmp, "{}").at("code") == "depot_empty");
    CHECK(scan(tmp, "bad").at("code") == "depot_empty");
    CHECK(snapshot() == original);
    CHECK(scan(tmp, changed).at("state") == "saved");
    CHECK(snapshot().at("items") == changed);
    maaweb::test::write_text(tmp.path / "data/depot/stub/Official.json", "broken");
    CHECK(snapshot().at("available") == false);
    maaweb::test::write_text(tmp.path / "data/depot/stub/Official.json",
        R"({"synced_at":"invalid","items":{"30012":128}})");
    CHECK(snapshot().at("available") == false);
}

TEST_CASE("仓库：写入失败不发布成功")
{
    TempDir tmp;
    maaweb::test::write_text(tmp.path / "data", "blocked");
    CHECK(scan(tmp, R"({"30012":1})").at("code") == "depot_write_failed");
}

TEST_CASE("仓库：工具链隔离队列下标、热更与运行事件")
{
    TaskRunTracker tracker;
    tracker.register_active_tasks({ { 0, "Depot", 42 } }, true, "Bilibili", "stub");
    auto start = chain("start");
    REQUIRE(tracker.observe("task_chain", start));
    CHECK(start.at("client_type") == "Bilibili");
    CHECK(start.at("core_mode") == "stub");
    CHECK(start.at("run_source") == "tool");
    CHECK(tracker.active_tasks().empty());
    CHECK_FALSE(tracker.active_task_id(0));
    auto end = chain("completed");
    REQUIRE(tracker.observe("task_chain", end));
    Json summary { { "task_id", 42 } };
    REQUIRE(tracker.observe("completed", summary));
    CHECK(summary.at("run_source") == "tool");
    CHECK_FALSE(tracker.tool_run());
    tracker.register_active_tasks({ { 0, "Fight", 43 } });
    CHECK_FALSE(tracker.tool_run());
    CHECK(tracker.active_task_id(0) == 43);
}

TEST_CASE("公招与干员识别：仅提交匹配任务的成功快照，按来源隔离")
{
    using maaweb::webui::recognition::Kind;
    TempDir tmp;
    const auto recruit = Json::parse(R"({
        "task_chain":"Recruit","task_id":17,"kind":"recruit_result",
        "params":{"level":4,"tags":["治疗","近战位"],"result":[{"tags":["治疗","近战位"],
            "level":4,"opers":[{"id":"char_196_sunbr","name":"古米","level":4}]}]}
    })");
    const auto box = Json::parse(R"({
        "task_chain":"OperBox","task_id":17,"done":true,"count":1,"own_opers":[
            {"id":"char_002_amiya","name":"阿米娅","own":true,"level":80,"elite":2,"potential":6,"rarity":5}]
    })");
    const auto run = [&](Json payload, bool tool, const char* action = "completed") {
        std::vector<Json> events;
        const bool calc = payload.at("task_chain") == "Recruit";
        const char* type = calc ? "subtask" : "operbox.info";
        {
            RecognitionStore store(tmp.path, [&](const std::string& name, const Json& e) {
                events.push_back({ { "name", name }, { "event", e } });
            });
            Json lifecycle = { { "task_chain", payload.at("task_chain") }, { "task_id", 17 },
                { "action", "start" }, { "client_type", "Official" }, { "core_mode", "stub" } };
            if (tool)
                lifecycle["run_source"] = "tool";
            store.on_event("task_chain", lifecycle);
            store.on_event(type, payload);
            auto stale = payload;
            stale["task_id"] = 16;
            stale[calc ? "params" : "own_opers"] = nullptr;
            store.on_event(type, stale);
            lifecycle["action"] = action;
            store.on_event("task_chain", lifecycle);
            store.on_event(type, payload);
        }
        return events;
    };
    const auto snapshot = [&](Kind kind) { return read_snapshot(tmp.path, "Official", "stub", kind); };
    CHECK(run(recruit, false).empty());
    CHECK(snapshot(Kind::Recruit).at("available") == false);
    auto events = run(recruit, true);
    REQUIRE(events.size() == 2);
    CHECK(events.back().at("name") == "recruit");
    CHECK(events.back().at("event").at("state") == "saved");
    const auto calc = snapshot(Kind::Recruit);
    CHECK(calc.at("result") == recruit.at("params").at("result"));
    auto changed = recruit;
    changed["params"]["tags"] = { "输出" };
    CHECK(run(changed, false).empty());
    CHECK(run(changed, true, "error").back().at("event").at("code") == "recruit_failed");
    changed["params"]["result"] = Json::array();
    CHECK(run(changed, true).back().at("event").at("code") == "recruit_empty");
    CHECK(snapshot(Kind::Recruit) == calc);
    events = run(box, false);
    REQUIRE(events.size() == 2);
    CHECK(events.back().at("name") == "operbox");
    CHECK(events.back().at("event").at("state") == "saved");
    const auto saved = snapshot(Kind::OperBox);
    CHECK(saved.at("source") == "local");
    CHECK(saved.at("own_opers") == box.at("own_opers"));
    CHECK_FALSE(saved.at("own_opers").front().contains("skills"));
    CHECK(read_snapshot(tmp.path, "Official", "native", Kind::OperBox).at("available") == false);
    CHECK(read_snapshot(tmp.path, "Bilibili", "stub", Kind::OperBox).at("available") == false);
    auto partial = box;
    partial["own_opers"][0]["level"] = 42;
    CHECK(run(partial, true, "stopped").back().at("event").at("state") == "stopped");
    partial["done"] = false;
    CHECK(run(partial, true).back().at("event").at("code") == "operbox_empty");
    partial["done"] = true;
    partial.erase("own_opers");
    partial["count"] = 0;
    CHECK(run(partial, true).back().at("event").at("code") == "operbox_empty");
    partial = box;
    partial["own_opers"][0]["id"] = "";
    CHECK(run(partial, true).back().at("event").at("code") == "operbox_empty");
    CHECK(snapshot(Kind::OperBox) == saved);
    maaweb::test::write_text(tmp.path / "data/operbox/stub/Official/OperBoxData.json", "broken");
    CHECK(snapshot(Kind::OperBox).at("available") == false);
}
