// 任务描述符、字段校验与未知字段透传、队列规范化、持久化与热更新。
#include "config/config_store.h"
#include "core/core_stub.h"
#include "http/http_api.h"
#include "resources/stage_catalog.h"
#include "schedule/records.h"
#include "tasks/fight.h"
#include "tasks/queue_control.h"
#include "tasks/record_writer.h"
#include "tasks/task_queue.h"
#include "tasks/task_registry.h"
#include "tasks/task_run_tracker.h"
#include "test_util.h"

#include <doctest/doctest.h>
#include <nlohmann/json.hpp>

#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace {

namespace tasks = maaweb::webui::tasks;
namespace core = maaweb::webui::core;
namespace cfg = maaweb::webui::config;
namespace http = maaweb::webui::http;

using maaweb::test::read_text;
using maaweb::test::TempDir;
using maaweb::test::write_text;

struct TaskApiFixture {
    std::mutex mutex;
    tasks::StartCoordinator coordinator;
    const std::function<void()> shutdown;
    maaweb::webui::resources::StageCatalog stages;
    http::HttpServerConfig api;

    TaskApiFixture(const std::filesystem::path& data_dir, cfg::ConfigStore& store,
        std::unique_ptr<core::MaaCoreAdapter>& adapter, tasks::TaskRunTracker& tracker)
        : coordinator(store, adapter, tracker, mutex)
        , stages({ }, [&store] { return cfg::doc_client_type(store.document()); }, [] { return 0; })
    {
        const maaweb::webui::app::DaemonContext ctx {
            mutex, store, adapter, tracker, coordinator, shutdown, stages, data_dir
        };
        http::bind_tasks_api(api, ctx);
        http::bind_config_api(api, ctx, { });
    }
};

const nlohmann::json* find_field_in_desc(
    const nlohmann::json& desc, const std::string& type, const std::string& field_name)
{
    for (const auto& type_item : desc.at("types")) {
        if (type_item.at("type") == type) {
            for (const auto& field : type_item.at("fields")) {
                if (field.at("name") == field_name) {
                    return &field;
                }
            }
        }
    }
    return nullptr;
}

} // namespace

// ---- 描述符序列化（GET /api/tasks/types）----

TEST_CASE("describe_task_types：类型唯一，数字枚举保留 JSON 类型，排除全局派生字段")
{
    const nlohmann::json desc = tasks::describe_task_types();
    REQUIRE(desc.at("types").is_array());
    std::set<std::string> names;
    for (const auto& item : desc.at("types")) {
        const auto type = item.at("type").get<std::string>();
        CAPTURE(type);
        CHECK_FALSE(type.empty());
        CHECK(names.insert(type).second);
        CHECK_FALSE(item.at("label_key").get<std::string>().empty());
        CHECK(item.at("runtime_params_supported").is_boolean());
        REQUIRE(item.at("fields").is_array());
    }

    const auto* mode = find_field_in_desc(desc, "Recruit", "extra_tags_mode");
    REQUIRE(mode != nullptr);
    CHECK(mode->at("kind") == "enum");
    CHECK(mode->at("runtime_editable").is_boolean());
    CHECK(mode->at("default").is_number_integer());
    const auto& values = mode->at("values");
    REQUIRE(values.is_array());
    REQUIRE_FALSE(values.empty());
    for (const auto& value : values) {
        CHECK(value.is_number_integer());
    }

    // 全局派生字段不进入 descriptor；一次性加急许可不落盘，由 /api/start 注入
    CHECK(find_field_in_desc(desc, "StartUp", "client_type") == nullptr);
    CHECK(find_field_in_desc(desc, "CloseDown", "client_type") == nullptr);
    CHECK(find_field_in_desc(desc, "Fight", "client_type") == nullptr);
    CHECK(find_field_in_desc(desc, "Fight", "server") == nullptr);
    CHECK(find_field_in_desc(desc, "Recruit", "server") == nullptr);
    CHECK(find_field_in_desc(desc, "Recruit", "expedite") == nullptr);
}

TEST_CASE("Award 月度兑换：仅六个可选 core 布尔参数，默认关闭且运行中不可编辑")
{
    using nlohmann::json;
    const auto desc = tasks::describe_task_types();
    for (const std::string key : { "green_ticket_floor1", "green_ticket_floor2_headhunting_permit",
             "green_ticket_floor2_recruitment_permit", "yellow_ticket_headhunting_permit",
             "yellow_ticket_module_data_block", "red_ticket_module_data_block" }) {
        CAPTURE(key);
        const auto* field = find_field_in_desc(desc, "Award", key);
        REQUIRE(field != nullptr);
        CHECK(field->at("kind") == "bool");
        CHECK(field->at("default") == false);
        CHECK_FALSE(field->value("required", false));
        CHECK(field->at("runtime_editable") == false);

        json entry = { { "type", "Award" }, { "params", { { key, true } } } };
        CHECK(tasks::validate_task_entry(entry).normalized.at("params") == entry.at("params"));
        entry["params"][key] = 1;
        const auto bad = tasks::validate_task_entry(entry);
        CHECK_FALSE(bad.ok);
        CHECK(bad.field == "params." + key);
        CHECK(bad.reason == "invalid_type");
    }
    for (const auto* key : { "green_ticket_store", "yellow_ticket_store", "red_ticket_store" })
        CHECK(find_field_in_desc(desc, "Award", key) == nullptr);
    CHECK(find_field_in_desc(desc, "Mall", "credit_fight_once_a_day") == nullptr);
    CHECK(find_field_in_desc(desc, "Mall", "visit_friends_once_a_day") == nullptr);
}

// ---- 条目校验与规范化 ----

TEST_CASE("有效条目：缺省 enabled=true / params={}，输出规范化为三字段且不注入字段默认值")
{
    const auto result = tasks::validate_task_entry(nlohmann::json { { "type", "Fight" } });
    REQUIRE(result.ok);
    CHECK(result.normalized == nlohmann::json {
              { "type", "Fight" },
              { "enabled", true },
              { "params", nlohmann::json::object() },
          });
}

TEST_CASE("name 可选：规范化 trim/去换行，空名省略")
{
    {
        const auto r = tasks::validate_task_entry(nlohmann::json {
            { "type", "Fight" },
            { "name", "  1-7 刷铁\r\n  " },
            { "enabled", true },
            { "params", { { "stage", "1-7" } } },
        });
        REQUIRE(r.ok);
        CHECK(r.normalized.at("name") == "1-7 刷铁");
        CHECK(r.normalized.at("params").at("stage") == "1-7");
    }
    {
        const auto r = tasks::validate_task_entry(nlohmann::json {
            { "type", "Fight" },
            { "name", " \r\n\t " },
        });
        REQUIRE(r.ok);
        CHECK_FALSE(r.normalized.contains("name"));
    }
}

TEST_CASE("条目结构错误：定位字段和拒绝原因")
{
    using nlohmann::json;
    struct BadEntry {
        json entry;
        const char* field;
        const char* reason;
    };
    const BadEntry cases[] = {
        { json::object(), "type", "missing_field" },
        { { { "type", "" } }, "type", "invalid_type" },
        { { { "type", "Nope" } }, "type", "unknown_type" },
        { { { "type", "Fight" }, { "name", 42 } }, "name", "invalid_type" },
        { { { "type", "Fight" }, { "enabled", "yes" } }, "enabled", "invalid_enabled" },
        { { { "type", "Fight" }, { "params", json::array() } }, "params", "invalid_params_type" },
        { { { "type", "Fight" }, { "params", json::object() }, { "extra", 1 } },
            "extra", "invalid_field" },
    };
    for (const auto& [entry, field, reason] : cases) {
        CAPTURE(entry);
        const auto r = tasks::validate_task_entry(entry);
        CHECK_FALSE(r.ok);
        CHECK(r.field == field);
        CHECK(r.reason == reason);
    }
}

TEST_CASE("Mall / Award GUI 按任务校验布尔开关，读取默认值不补写旧队列")
{
    using nlohmann::json;
    const auto check = [](const char* type, const std::string& section, const json& defaults, auto read) {
        CAPTURE(type);
        json entry = { { "type", type }, { "enabled", true }, { "params", json::object() } };
        CHECK(tasks::validate_task_entry(entry).normalized == entry);
        CHECK(read(entry) == defaults);
        entry["gui"][section] = json::object();
        CHECK_FALSE(tasks::validate_task_entry(entry).normalized.contains("gui"));
        entry["gui"][section] = nullptr;
        const auto bad = tasks::validate_task_entry(entry);
        CHECK_FALSE(bad.ok);
        CHECK(bad.field == "gui." + section);
        CHECK(bad.reason == "invalid_type");

        entry["gui"]["future"] = 42;
        entry["gui"][section] = { { "future", { 1, 2 } } };
        for (const auto& [key, value] : defaults.items()) {
            CAPTURE(key);
            auto edited = entry;
            auto& flag = edited["gui"][section][key];
            flag = !value.get<bool>();
            const auto valid = tasks::validate_task_entry(edited);
            REQUIRE(valid.ok);
            CHECK(valid.normalized == edited);
            auto effective = defaults;
            effective[key] = flag;
            CHECK(read(valid.normalized) == effective);

            // 总开关缺省关闭时也要校验购买目标。
            flag = "true";
            const auto invalid = tasks::validate_task_entry(edited);
            CHECK_FALSE(invalid.ok);
            CHECK(invalid.field == "gui." + section + "." + key);
            CHECK(invalid.reason == "invalid_type");
            edited["type"] = "Fight";
            CHECK(tasks::validate_task_entry(edited).normalized == edited);
        }
    };
    check("Mall", "mall", { { "credit_fight_once_a_day", true }, { "visit_friends_once_a_day", false } },
        tasks::mall_gui_switches);
    const json award_defaults = json::parse(R"({
        "green_ticket_store":false,"green_ticket_floor1":true,
        "green_ticket_floor2_headhunting_permit":true,"green_ticket_floor2_recruitment_permit":true,
        "yellow_ticket_store":false,"yellow_ticket_headhunting_permit":true,
        "yellow_ticket_module_data_block":true,"red_ticket_store":false
    })");
    check("Award", "award", award_defaults, tasks::award_gui_switches);
}

TEST_CASE("Mall / Award GUI 整队、单项与配置读写：清除误填的 GUI 参数，错误不落盘")
{
    using nlohmann::json;
    TempDir tmp;
    const auto file = tmp.path / "maaweb.json";
    cfg::ConfigStore store { file };
    REQUIRE(store.load_and_init().ok);
    std::unique_ptr<core::MaaCoreAdapter> adapter;
    tasks::TaskRunTracker tracker;
    TaskApiFixture fixture(tmp.path, store, adapter, tracker);
    auto& api = fixture.api;
    auto queue = json::parse(R"([
        {"type":"Mall","enabled":true,"params":{"credit_fight":true,"future":1},
         "gui":{"mall":{"credit_fight_once_a_day":false,"future":2}}},
        {"type":"Award","enabled":true,"params":{"mail":true,"green_ticket_floor1":true,"future":3},
         "gui":{"award":{"green_ticket_floor1":false,"green_ticket_floor2_recruitment_permit":true},"future":4}}
    ])");
    auto incoming = queue;
    incoming[0]["params"].update(json::parse(R"({"gui":{},"records":{},"visit_friends_once_a_day":true,
        "credit_fight_once_a_day":true,"CreditFightLastTime":"old","VisitFriendsOnceADay":false})"));
    incoming[1]["params"].update(json::parse(R"({"gui":{},"records":{},"green_ticket_store":true,
        "yellow_ticket_store":true,"red_ticket_store":true,"YellowTicketStoreLastDate":"old","RedTicketStore":true})"));
    REQUIRE(api.put_tasks(json { { "queue", incoming } }.dump()).status == 200);
    CHECK(json::parse(api.get_tasks().body).at("queue") == queue);
    CHECK(json::parse(read_text(file)).at("task_queue") == queue);

    const auto single = api.put_task_params(1,
        R"({"params":{"red_ticket_store":true,"red_ticket_module_data_block":false}})");
    REQUIRE(single.status == 200);
    queue[1]["params"] = { { "red_ticket_module_data_block", false } };
    CHECK(json::parse(single.body).at("entry") == queue[1]);
    const auto before = read_text(file);
    CHECK(json::parse(before).at("task_queue") == queue);

    const auto rejected = [&](const http::ApiReply& reply, int index, const char* field) {
        REQUIRE(reply.status == 400);
        const json params = { { "index", index }, { "field", field }, { "reason", "invalid_type" } };
        CHECK(json::parse(reply.body) == json { { "error", "invalid_task_entry" }, { "params", params } });
        CHECK(read_text(file) == before);
        CHECK(store.document() == json::parse(before));
    };
    rejected(api.put_task_params(1, R"({"params":{"red_ticket_module_data_block":null}})"),
        1, "params.red_ticket_module_data_block");
    queue[1]["gui"]["award"]["yellow_ticket_store"] = 0;
    rejected(api.put_tasks(json { { "queue", queue } }.dump()), 1, "gui.award.yellow_ticket_store");
    auto doc = store.document();
    doc["task_queue"][0]["gui"]["mall"]["visit_friends_once_a_day"] = nullptr;
    rejected(api.put_config(doc.dump()), 0, "gui.mall.visit_friends_once_a_day");
}

TEST_CASE("Infrast GUI 保留可选偏好和未知字段，周排班沿用 Fight 的 ISO 星期范围")
{
    using nlohmann::json;
    json entry = { { "type", "Infrast" }, { "enabled", true },
        { "params", { { "facility", { "Trade", "Mfg" } } } } };
    CHECK(tasks::validate_task_entry(entry).normalized == entry);
    entry["gui"]["infrast"] = json::object();
    CHECK_FALSE(tasks::validate_task_entry(entry).normalized.contains("gui"));

    entry["gui"]["future"] = true;
    auto& gui = entry["gui"]["infrast"];
    gui = { { "use_weekly_schedule", true }, { "plan_auto", false }, { "future", 42 } };
    CHECK(tasks::validate_task_entry(entry).normalized == entry);
    gui["weekly_schedule"] = json::array();
    CHECK(tasks::validate_task_entry(entry).normalized == entry);
    gui["use_weekly_schedule"] = false;
    gui["weekly_schedule"] = { 7, 3, 1 };
    gui["plan_auto"] = true;
    CHECK(tasks::validate_task_entry(entry).normalized == entry);

    for (const std::string field : { "use_weekly_schedule", "plan_auto", "weekly_schedule" }) {
        CAPTURE(field);
        auto bad = entry;
        bad["gui"]["infrast"][field] = 1;
        const auto result = tasks::validate_task_entry(bad);
        CHECK_FALSE(result.ok);
        CHECK(result.field == "gui.infrast." + field);
        CHECK(result.reason == (field == "weekly_schedule" ? "invalid_field" : "invalid_type"));
    }
    for (const std::string bad : { "[0]", "[1,8]", "[1.0]", "[true]", "[\"1\"]", "[null]" }) {
        CAPTURE(bad);
        gui["weekly_schedule"] = json::parse(bad);
        const auto result = tasks::validate_task_entry(entry);
        CHECK_FALSE(result.ok);
        CHECK(result.field == "gui.infrast.weekly_schedule");
        CHECK(result.reason == "invalid_field");
    }
    gui = nullptr;
    CHECK(tasks::validate_task_entry(entry).field == "gui.infrast");
    entry["type"] = "Award";
    CHECK(tasks::validate_task_entry(entry).normalized == entry);
}

TEST_CASE("Infrast GUI 校验完整房间表，只有启用顺序与 facility 一致才保留")
{
    using nlohmann::json;
    json entry = { { "type", "Infrast" }, { "enabled", true },
        { "params", { { "facility", { "Trade", "Mfg" } } } } };
    auto& rooms = entry["gui"]["infrast"]["rooms"];
    for (const std::string room : { "Trade", "Power", "Mfg", "Office", "Control", "Reception",
             "Recycle", "Dorm", "Processing", "Training", "AssistantChange" }) {
        rooms.push_back({ { "room", room }, { "enabled", room == "Trade" || room == "Mfg" } });
    }
    rooms[0]["future"] = 42;
    CHECK(tasks::validate_task_entry(entry).normalized == entry);

    SUBCASE("拒绝结构错误、空名、重复及缺失的房间")
    {
        const auto invalid_items = json::array({ nullptr, "Power", { { "room", "Power" } },
            { { "room", 1 }, { "enabled", true } }, { { "room", "Power" }, { "enabled", 1 } },
            { { "room", "" }, { "enabled", false } }, rooms[0] });
        for (const auto& bad : invalid_items) {
            CAPTURE(bad);
            rooms.push_back(bad);
            const auto result = tasks::validate_task_entry(entry);
            CHECK_FALSE(result.ok);
            CHECK(result.field == "gui.infrast.rooms");
            rooms.erase(rooms.size() - 1);
        }
        rooms.erase(1);
        CHECK(tasks::validate_task_entry(entry).reason == "invalid_field");
        rooms = json::object();
        CHECK(tasks::validate_task_entry(entry).reason == "invalid_type");
    }
    SUBCASE("保留扩展房间和额外字段，启用顺序变化时清除空偏好")
    {
        rooms.push_back({ { "room", "Future" }, { "enabled", false } });
        CHECK(tasks::validate_task_entry(entry).normalized == entry);
        entry["params"]["facility"] = { "Mfg", "Trade" };
        const auto result = tasks::validate_task_entry(entry);
        REQUIRE(result.ok);
        CHECK_FALSE(result.normalized.contains("gui"));
        CHECK(result.normalized.at("params") == entry.at("params"));
    }
    SUBCASE("单项改参清除失配的房间表，整队和整份配置拒绝无效偏好且不写盘")
    {
        TempDir tmp;
        const auto file = tmp.path / "maaweb.json";
        cfg::ConfigStore store { file };
        REQUIRE(store.load_and_init().ok);
        std::unique_ptr<core::MaaCoreAdapter> adapter;
        tasks::TaskRunTracker tracker;
        TaskApiFixture fixture(tmp.path, store, adapter, tracker);
        auto& api = fixture.api;
        entry["gui"]["infrast"]["weekly_schedule"] = { 1, 7 };
        const json award = { { "type", "Award" }, { "enabled", true }, { "params", json::object() } };
        json queue = json::array({ award, entry });
        REQUIRE(api.put_tasks(json { { "queue", queue } }.dump()).status == 200);
        CHECK(json::parse(api.get_tasks().body).at("queue") == queue);

        const auto single = api.put_task_params(1, R"({"params":{"facility":["Mfg"]}})");
        REQUIRE(single.status == 200);
        queue[1]["params"]["facility"] = { "Mfg" };
        queue[1]["gui"]["infrast"].erase("rooms");
        CHECK(json::parse(single.body).at("entry") == queue[1]);
        CHECK(json::parse(api.get_tasks().body).at("queue") == queue);
        const auto before = read_text(file);
        CHECK(json::parse(before).at("task_queue") == queue);

        queue[1]["gui"]["infrast"]["plan_auto"] = "true";
        auto doc = store.document();
        doc["task_queue"] = queue;
        const json error_params = { { "index", 1 }, { "field", "gui.infrast.plan_auto" },
            { "reason", "invalid_type" } };
        const auto check_error = [&](const http::ApiReply& reply) {
            REQUIRE(reply.status == 400);
            CHECK(json::parse(reply.body) == json { { "error", "invalid_task_entry" }, { "params", error_params } });
            CHECK(read_text(file) == before);
            CHECK(store.document() == json::parse(before));
        };
        check_error(api.put_tasks(json { { "queue", queue } }.dump()));
        check_error(api.put_config(doc.dump()));
    }
}

TEST_CASE("Recruit：空星级数组、停用缓存校验、旧支援机械参数优先级")
{
    using nlohmann::json;
    const json params = {
        { "select", json::array() },
        { "confirm", json::array() },
        { "skip_robot", true },
        { "preserve_tags", json::array() },
        { "PreferTagEnabled", true },
        { "gui", true },
        { "custom", 42 },
    };
    const json cache = { { "disabled_preserve_tags", { "支援机械" } },
        { "disabled_first_tags", json::array() } };
    json entry = { { "type", "Recruit" }, { "params", params },
        { "gui", { { "recruit", cache }, { "future", true } } } };
    const auto valid = tasks::validate_task_entry(entry);
    REQUIRE(valid.ok);
    CHECK(valid.normalized["gui"] == entry["gui"]);
    CHECK_FALSE(valid.normalized["params"].contains("PreferTagEnabled"));
    CHECK_FALSE(valid.normalized["params"].contains("gui"));
    CHECK(valid.normalized["params"]["custom"] == 42);
    entry["params"].erase("preserve_tags");
    const auto legacy = tasks::validate_task_entry(entry);
    REQUIRE(legacy.ok);
    CHECK_FALSE(legacy.normalized["gui"]["recruit"].contains("disabled_preserve_tags"));
    CHECK(legacy.normalized["params"]["skip_robot"] == true);
    CHECK_FALSE(legacy.normalized["params"].contains("preserve_tags"));

    for (const auto* field : { "select", "confirm" }) {
        auto bad = entry;
        bad["params"][field] = { "4" };
        CHECK_FALSE(tasks::validate_task_entry(bad).ok);
    }
    auto bad_time = entry;
    bad_time["params"]["recruitment_time"]["3"] = "09:00";
    CHECK(tasks::validate_task_entry(bad_time).field == "params.recruitment_time");
    entry["gui"]["recruit"]["disabled_first_tags"] = { 1 };
    CHECK(tasks::validate_task_entry(entry).field == "gui.recruit.disabled_first_tags");
    entry["gui"]["recruit"] = { { "disabled_level3_recruitment_permit_reserve", 1000 } };
    CHECK(tasks::validate_task_entry(entry).reason == "invalid_range");
    entry["gui"]["recruit"] = false;
    CHECK(tasks::validate_task_entry(entry).field == "gui.recruit");
    entry["gui"] = json::array();
    CHECK(tasks::validate_task_entry(entry).field == "gui");
}

TEST_CASE("Recruit：持久化 expedite 规范化移除（仅本轮由启动请求注入）")
{
    using nlohmann::json;
    for (const auto& value : { json(true), json(false), json("yes") }) {
        CAPTURE(value);
        const auto r = tasks::validate_task_entry(json {
            { "type", "Recruit" },
            { "params", { { "select", { 4 } }, { "confirm", { 4 } }, { "expedite", value }, { "custom", 42 } } },
        });
        REQUIRE(r.ok);
        CHECK_FALSE(r.normalized.at("params").contains("expedite"));
        CHECK(r.normalized.at("params").at("custom") == 42);
    }
}

TEST_CASE("SwitchTheme.themes：缺省规范化为 []（core set_params 要求键存在）")
{
    const auto r = tasks::validate_task_entry({ { "type", "SwitchTheme" } });
    REQUIRE(r.ok);
    CHECK(r.normalized.at("params").at("themes") == nlohmann::json::array());
}

TEST_CASE("StartUp：账号名规范化、GUI 键剥离与按连接/客户端门控")
{
    using nlohmann::json;
    const json raw = {
        { "type", "StartUp" },
        { "params",
            { { "account_name", "  123****4567  " }, { "start_game_enabled", true },
                { "AccountSwitchEnabled", true }, { "account_switch_enabled", true },
                { "gui", true }, { "client_type", "YoStarEN" } } },
    };
    const auto official = tasks::validate_task_entry(raw);
    REQUIRE(official.ok);
    CHECK(official.normalized.at("params").at("account_name") == "123****4567");
    CHECK(official.normalized.at("params").at("start_game_enabled") == true);
    for (const auto* stripped : { "AccountSwitchEnabled", "account_switch_enabled", "gui",
             "client_type" }) {
        CHECK_FALSE(official.normalized.at("params").contains(stripped));
    }
    // 旧配置缺少 gui.startup 时按账号名非空迁移为开启。
    CHECK(official.normalized.at("gui").at("startup").at("account_switch_enabled") == true);

    // 显式关闭开关保留账号名，规范化不丢用户输入。
    auto switched_off = raw;
    switched_off["gui"] = { { "startup", { { "account_switch_enabled", false } } },
        { "future", 1 } };
    const auto off = tasks::validate_task_entry(switched_off);
    REQUIRE(off.ok);
    CHECK(off.normalized.at("gui").at("startup").at("account_switch_enabled") == false);
    CHECK(off.normalized.at("gui").at("future") == 1);
    CHECK(off.normalized.at("params").at("account_name") == "123****4567");

    // 仅 Official/Bilibili/txwy/YoStarKR 支持账号切换。
    for (const char* client : { "Official", "Bilibili", "txwy", "YoStarKR" }) {
        const auto kept = tasks::validate_task_entry(
            raw, tasks::TaskContext { client, false });
        REQUIRE(kept.ok);
        CHECK(kept.normalized.at("params").at("account_name") == "123****4567");
    }
    for (const char* client : { "YoStarEN", "YoStarJP" }) {
        const auto cleared = tasks::validate_task_entry(
            raw, tasks::TaskContext { client, false });
        REQUIRE(cleared.ok);
        CHECK_FALSE(cleared.normalized.at("params").contains("account_name"));
        CHECK(cleared.normalized.at("params").at("start_game_enabled") == true);
    }
    for (const char* client : { "Official", "YoStarKR" }) {
        const auto pc = tasks::validate_task_entry(
            raw, tasks::TaskContext { client, true });
        REQUIRE(pc.ok);
        CHECK_FALSE(pc.normalized.at("params").contains("account_name"));
        CHECK(pc.normalized.at("params").at("start_game_enabled") == false);
    }

    // gui.startup 结构或键类型错误拒绝。
    for (const auto& bad_gui : { json { { "startup", false } },
             json { { "startup", { { "account_switch_enabled", "yes" } } } } }) {
        auto bad = raw;
        bad["gui"] = bad_gui;
        CHECK_FALSE(tasks::validate_task_entry(bad).ok);
    }
}

TEST_CASE("字段级校验：类型 / 枚举 / 范围 / 必填")
{
    using nlohmann::json;
    struct BadParams {
        const char* type;
        json params;
        const char* field;
        const char* reason;
    };
    const BadParams cases[] = {
        { "SwitchTheme", { { "themes", "x" } }, "params.themes", "invalid_type" },
        { "SwitchTheme", { { "themes", { 1 } } }, "params.themes", "invalid_type" },
        { "Fight", { { "times", "many" } }, "params.times", "invalid_type" },
        { "Fight", { { "drops", json::array() } }, "params.drops", "invalid_type" },
        { "Fight", { { "medicine_expire_days", -1 } }, "params.medicine_expire_days", "invalid_range" },
        { "Fight", { { "series", 11 } }, "params.series", "invalid_range" },
        { "Infrast", json::object(), "params.facility", "missing_field" },
        { "Infrast", { { "mode", 123 } }, "params.mode", "invalid_field" },
        { "Infrast", { { "facility", { "Power" } }, { "drones", "Unknown" } },
            "params.drones", "invalid_field" },
        { "Recruit", json::object(), "params.select", "missing_field" },
        { "Recruit", { { "select", nullptr }, { "confirm", { 4 } } }, "params.select", "invalid_type" },
        { "Recruit", { { "select", { 4 } }, { "confirm", "x" } }, "params.confirm", "invalid_type" },
        { "Recruit", { { "select", { 4 } }, { "confirm", { 4 } }, { "extra_tags_mode", 3 } },
            "params.extra_tags_mode", "invalid_field" },
        { "Recruit", { { "select", { 4 } }, { "confirm", { 4 } }, { "preserve_tags", { 1 } } },
            "params.preserve_tags", "invalid_type" },
        { "Roguelike", { { "mode", 3 } }, "params.mode", "invalid_field" },
        { "Roguelike", { { "core_char_list", json::object() } }, "params.core_char_list", "invalid_type" },
        { "Roguelike", { { "blackflow_start_rewards", 4096 } }, "params.blackflow_start_rewards",
            "invalid_range" },
    };
    for (const auto& [type, params, field, reason] : cases) {
        CAPTURE(type);
        CAPTURE(params);
        const auto r = tasks::validate_task_entry({ { "type", type }, { "params", params } });
        CHECK_FALSE(r.ok);
        CHECK(r.field == field);
        CHECK(r.reason == reason);
    }
}

TEST_CASE("合法参数原样保留：枚举、嵌套数组、未知字段，不补默认值")
{
    struct ValidParams {
        const char* type;
        nlohmann::json params;
    };
    const ValidParams cases[] = {
        { "SwitchTheme", { { "themes", nlohmann::json::array() } } },
        { "SwitchTheme", { { "themes", { "蚀雨", "蚀雨", "NightTheme" } } } },
        { "Fight", { { "times", 2 }, { "drops", { { "30011", 3 } } }, { "custom_future_key", { { "nested", true } } } } },
        { "Infrast", { { "facility", { "Power" } }, { "drones", "CombatRecord" } } },
        { "Infrast", { { "facility", { "Manufacture", "Trade" } } } },
        { "Recruit", { { "select", { 4 } }, { "confirm", { 4 } }, { "extra_tags_mode", 2 }, { "preserve_tags", { "支援机械" } } } },
        { "Roguelike",
            { { "mode", 1 }, { "investment_with_more_score", true }, { "investments_count", 999 },
                { "stop_when_investment_full", true },
                { "core_char_list", { { { "name", "清流" }, { "use_support", false } } } },
                { "blackflow_start_rewards", 4095 }, { "preserve_unknown", { { "k", "v" } } } } },
    };
    for (const auto& [type, params] : cases) {
        CAPTURE(type);
        CAPTURE(params);
        const auto r = tasks::validate_task_entry({ { "type", type }, { "params", params } });
        REQUIRE(r.ok);
        CHECK(r.normalized.at("params") == params);
    }
}

TEST_CASE("派生字段规范化清理与注入：旧值忽略、按全局客户端映射覆盖")
{
    // 旧队列残留的派生字段校验后清理，不落盘
    const auto startup = tasks::validate_task_entry(nlohmann::json {
        { "type", "StartUp" }, { "params", { { "client_type", "YoStarEN" }, { "account_name", "x" } } } });
    REQUIRE(startup.ok);
    CHECK_FALSE(startup.normalized.at("params").contains("client_type"));
    CHECK(startup.normalized.at("params").at("account_name") == "x");

    const auto fight = tasks::validate_task_entry(nlohmann::json {
        { "type", "Fight" },
        { "params", { { "stage", "1-7" }, { "client_type", "YoStarEN" }, { "server", "US" } } } });
    REQUIRE(fight.ok);
    CHECK_FALSE(fight.normalized.at("params").contains("client_type"));
    CHECK_FALSE(fight.normalized.at("params").contains("server"));
    CHECK(fight.normalized.at("params").at("stage") == "1-7");

    const auto recruit = tasks::validate_task_entry(nlohmann::json {
        { "type", "Recruit" }, { "params", { { "server", "US" }, { "select", { 4 } }, { "confirm", { 4 } } } } });
    REQUIRE(recruit.ok);
    CHECK_FALSE(recruit.normalized.at("params").contains("server"));

    const auto closedown = tasks::validate_task_entry(nlohmann::json {
        { "type", "CloseDown" }, { "params", { { "client_type", "Official" } } } });
    REQUIRE(closedown.ok);
    CHECK(closedown.normalized.at("params").empty());

    // 派发注入覆盖旧值，其它参数保持不变
    nlohmann::json injected_startup = { { "client_type", "Official" }, { "account_name", "x" } };
    tasks::apply_derived_task_params("StartUp", injected_startup, "Official");
    CHECK(injected_startup.at("client_type") == "Official");
    CHECK(injected_startup.at("account_name") == "x");
    // 不支持账号切换的客户端清除账号名；PC 连接额外强制不启动客户端。
    tasks::apply_derived_task_params("StartUp", injected_startup, "YoStarEN");
    CHECK(injected_startup.at("client_type") == "YoStarEN");
    CHECK_FALSE(injected_startup.contains("account_name"));
    nlohmann::json pc_startup = {
        { "account_name", " x " }, { "start_game_enabled", true }
    };
    tasks::apply_derived_task_params(
        "StartUp", pc_startup, tasks::TaskContext { "Official", true });
    CHECK_FALSE(pc_startup.contains("account_name"));
    CHECK(pc_startup.at("start_game_enabled") == false);
    // 开关关闭时不发送已保存账号名。
    nlohmann::json disabled_switch = { { "account_name", "x" } };
    const nlohmann::json gui_off = { { "startup", { { "account_switch_enabled", false } } } };
    tasks::apply_derived_task_params(
        "StartUp", disabled_switch, tasks::TaskContext { "Official", false }, &gui_off);
    CHECK_FALSE(disabled_switch.contains("account_name"));
    auto injected_fight = fight.normalized.at("params");
    const std::pair<const char*, const char*> servers[] = {
        { "Official", "CN" }, { "Bilibili", "CN" }, { "YoStarEN", "US" },
        { "YoStarJP", "JP" }, { "YoStarKR", "KR" }, { "txwy", "ZH_TW" },
    };
    for (const auto& [client, server] : servers) {
        tasks::apply_derived_task_params("Fight", injected_fight, client);
        CHECK(injected_fight.at("client_type") == client);
        CHECK(injected_fight.at("server") == server);
        CHECK(injected_fight.at("stage") == "1-7");
    }
    nlohmann::json injected_recruit = { { "server", "CN" } };
    tasks::apply_derived_task_params("Recruit", injected_recruit, "txwy");
    CHECK(injected_recruit.at("server") == "ZH_TW");
    nlohmann::json injected_award = { { "award", true } };
    tasks::apply_derived_task_params("Award", injected_award, "YoStarKR");
    CHECK_FALSE(injected_award.contains("client_type"));
    CHECK_FALSE(injected_award.contains("server"));
}

// ---- 队列校验 ----

TEST_CASE("队列：空数组通过、顺序保留、允许重复 type")
{
    {
        const auto r = tasks::validate_task_queue(nlohmann::json::array());
        REQUIRE(r.ok);
        CHECK(r.normalized == nlohmann::json::array());
    }
    {
        const nlohmann::json queue = nlohmann::json::array({
            { { "type", "StartUp" } },
            { { "type", "Fight" }, { "params", { { "stage", "1-7" } } } },
            { { "type", "Fight" }, { "params", { { "stage", "CE-6" } } } },
            { { "type", "Award" }, { "enabled", false } },
        });
        const auto r = tasks::validate_task_queue(queue);
        REQUIRE(r.ok);
        REQUIRE(r.normalized.size() == 4);
        CHECK(r.normalized.at(0).at("type") == "StartUp");
        CHECK(r.normalized.at(1).at("params").at("stage") == "1-7");
        CHECK(r.normalized.at(2).at("type") == "Fight");
        CHECK(r.normalized.at(2).at("params").at("stage") == "CE");
        CHECK(r.normalized.at(3).at("enabled") == false);
    }
}

TEST_CASE("队列：错误定位到具体下标 / 字段 / 原因，非数组报 queue")
{
    {
        const auto r = tasks::validate_task_queue(nlohmann::json::object());
        CHECK_FALSE(r.ok);
        CHECK(r.field == "queue");
        CHECK(r.reason == "invalid_type");
    }
    {
        const nlohmann::json queue = nlohmann::json::array({
            { { "type", "StartUp" } },
            { { "type", "Fight" }, { "params", { { "times", "bad" } } } },
        });
        const auto r = tasks::validate_task_queue(queue);
        CHECK_FALSE(r.ok);
        CHECK(r.index == 1);
        CHECK(r.field == "params.times");
        CHECK(r.reason == "invalid_type");
    }
}

// ---- ConfigStore::apply_task_queue ----

TEST_CASE("apply_task_queue：只替换 task_queue 槽位、保留未知字段、滚动 .bak、失败不改内存")
{
    TempDir tmp;
    const auto file = tmp.path / "config" / "maaweb.json";
    cfg::ConfigStore store { file };
    REQUIRE(store.load_and_init().ok);

    auto doc = store.document();
    doc["custom_unknown"] = { { "keep", true } };
    doc["task_queue"] = nlohmann::json::array({ { { "type", "Fight" } } });
    REQUIRE(tasks::ConfigUpdate(doc).apply(store).ok);

    const nlohmann::json queue = nlohmann::json::array({
        { { "type", "StartUp" }, { "enabled", false }, { "params", { { "account_name", "x" } } } },
        { { "type", "Fight" },
            { "name", "1-7 刷铁" },
            { "enabled", true },
            { "params", { { "stage", "1-7" } } } },
    });
    const auto result = store.apply_task_queue(queue);
    REQUIRE(result.ok);
    CHECK(result.status == 200);

    const auto after = store.document();
    CHECK(after.at("task_queue") == queue);
    CHECK(after.at("custom_unknown").at("keep") == true);
    CHECK(after.at("listen").at("host") == "127.0.0.1");
    CHECK(std::filesystem::exists(file.string() + ".bak"));

    const auto disk = nlohmann::json::parse(read_text(file));
    CHECK(disk.at("task_queue") == queue);

    const auto bad = store.apply_task_queue(nlohmann::json::object());
    CHECK_FALSE(bad.ok);
    CHECK(bad.status == 400);
    CHECK(bad.code == "invalid_task_queue");
    CHECK_FALSE(bad.error.empty());
    CHECK(store.document().at("task_queue") == queue);
}

TEST_CASE("apply_task_queue 写盘失败：500 config_write_failed 且内存不变")
{
    TempDir tmp;
    const auto blocker = tmp.path / "blocker";
    write_text(blocker, "x");
    const auto file = tmp.path / "blocker" / "maaweb.json";
    cfg::ConfigStore store { file };
    REQUIRE(store.load_and_init().ok); // 写失败不拒启，token 留内存
    const auto before = store.document();

    const auto result = store.apply_task_queue(nlohmann::json::array());
    CHECK_FALSE(result.ok);
    CHECK(result.status == 500);
    CHECK(result.code == "config_write_failed");
    CHECK(result.params.empty());
    CHECK(store.document() == before);
}

TEST_CASE("same_queue_structure：比较长度/type/enabled/name，不比较 params")
{
    const nlohmann::json a = nlohmann::json::array({
        { { "type", "StartUp" }, { "enabled", true }, { "params", nlohmann::json::object() } },
        { { "type", "Fight" }, { "enabled", false }, { "params", { { "times", 1 } } } },
    });
    const nlohmann::json b = nlohmann::json::array({
        { { "type", "StartUp" }, { "enabled", true }, { "params", { { "account_name", "x" } } } },
        { { "type", "Fight" }, { "enabled", false }, { "params", { { "times", 99 } } } },
    });
    CHECK(tasks::same_queue_structure(a, b));

    auto different_handle = b;
    different_handle[1]["enabled"] = true;
    CHECK_FALSE(tasks::same_queue_structure(a, different_handle));

    auto different_type = b;
    different_type[1]["type"] = "Award";
    CHECK_FALSE(tasks::same_queue_structure(a, different_type));

    auto renamed = b;
    renamed[1]["name"] = "1-7";
    CHECK_FALSE(tasks::same_queue_structure(a, renamed));

    auto shorter = b;
    shorter.erase(1);
    CHECK_FALSE(tasks::same_queue_structure(a, shorter));
    CHECK_FALSE(tasks::same_queue_structure(a, nlohmann::json::object()));
}

TEST_CASE("normalized_current_queue：兼容旧配置，区分队列损坏、未知类型与条目错误")
{
    nlohmann::json queue;
    nlohmann::json doc = { { "task_queue", nullptr } };
    std::vector<tasks::UnknownTaskEntry> unknown;
    REQUIRE_FALSE(tasks::normalized_current_queue(doc, queue, &unknown));
    CHECK(queue == nlohmann::json::array());
    CHECK(unknown.empty());

    doc["task_queue"] = "bad";
    auto error = tasks::normalized_current_queue(doc, queue);
    REQUIRE(error);
    CHECK(error->kind == tasks::QueueControlError::Kind::InvalidQueue);

    // 未登记类型不算队列损坏：原样保留并上报（否则整页队列不可用）。
    doc["task_queue"] = nlohmann::json::array({ { { "type", "Award" } }, { { "type", "Bad" } } });
    REQUIRE_FALSE(tasks::normalized_current_queue(doc, queue, &unknown));
    REQUIRE(unknown.size() == 1);
    CHECK(unknown[0].index == 1);
    CHECK(unknown[0].type == "Bad");
    CHECK(queue.at(1)
        == nlohmann::json { { "type", "Bad" }, { "enabled", true },
            { "params", nlohmann::json::object() } });

    // 结构错误仍然报错（未知类型同样受结构校验约束）。
    doc["task_queue"] = nlohmann::json::array(
        { { { "type", "Award" } }, { { "type", "Bad" }, { "params", "x" } } });
    error = tasks::normalized_current_queue(doc, queue);
    REQUIRE(error);
    CHECK(error->kind == tasks::QueueControlError::Kind::InvalidEntry);
    CHECK(error->index == 1);
    CHECK(error->field == "params");
    CHECK(error->reason == "invalid_params_type");
}

TEST_CASE("未登记任务类型：Reject 拒绝、Preserve 原样保留且幂等")
{
    using nlohmann::json;

    // 默认 Reject：写入请求与单项改参直接拒绝。
    const auto rejected = tasks::validate_task_entry(json { { "type", "UserDataUpdate" } });
    CHECK_FALSE(rejected.ok);
    CHECK(rejected.field == "type");
    CHECK(rejected.reason == "unknown_type");
    CHECK_FALSE(rejected.unknown_type);

    // Preserve：结构校验后原样保留，不做类型级参数校验与默认值补齐。
    const json raw = json {
        { "type", "UserDataUpdate" },
        { "name", "  更新数据  " },
        { "enabled", false },
        { "params",
            { { "UpdateOperBox", true }, { "TriggerInterval", 2 },
                { "future", { { "k", 1 } } } } },
        { "gui", { { "custom", 1 } } },
    };
    const auto preserved = tasks::validate_task_entry(
        raw, tasks::TaskContext { }, tasks::UnknownTaskType::Preserve);
    REQUIRE(preserved.ok);
    CHECK(preserved.unknown_type);
    CHECK(preserved.normalized == raw);

    // 规范化幂等：保留值再校验不变。
    const auto again = tasks::validate_task_entry(
        preserved.normalized, tasks::TaskContext { }, tasks::UnknownTaskType::Preserve);
    REQUIRE(again.ok);
    CHECK(again.normalized == preserved.normalized);

    // 缺省 enabled / params 时补结构默认，其余字段不动。
    const auto minimal = tasks::validate_task_entry(
        json { { "type", "DepotMaintain" } }, tasks::TaskContext { },
        tasks::UnknownTaskType::Preserve);
    REQUIRE(minimal.ok);
    CHECK(minimal.normalized
        == json { { "type", "DepotMaintain" }, { "enabled", true },
            { "params", json::object() } });

    // 结构错误在 Preserve 下仍然拒绝。
    for (const auto& bad : { json::array(),
             json { { "type", "UserDataUpdate" }, { "extra", 1 } },
             json { { "type", "UserDataUpdate" }, { "enabled", "yes" } },
             json { { "type", "UserDataUpdate" }, { "params", json::array() } },
             json { { "type", "UserDataUpdate" }, { "name", 1 } },
             json { { "type", "UserDataUpdate" }, { "gui", false } } }) {
        CAPTURE(bad);
        const auto result = tasks::validate_task_entry(
            bad, tasks::TaskContext { }, tasks::UnknownTaskType::Preserve);
        CHECK_FALSE(result.ok);
    }

    // 队列级：Preserve 上报未知条目并保持下标。
    const auto queue_result = tasks::validate_task_queue(
        json::array({ { { "type", "StartUp" } }, raw, { { "type", "Award" } } }),
        tasks::TaskContext { }, tasks::UnknownTaskType::Preserve);
    REQUIRE(queue_result.ok);
    REQUIRE(queue_result.unknown.size() == 1);
    CHECK(queue_result.unknown[0].index == 1);
    CHECK(queue_result.unknown[0].type == "UserDataUpdate");
    CHECK(queue_result.normalized.at(1) == raw);
    CHECK(tasks::validate_task_queue(
              json::array({ raw }), tasks::TaskContext { })
              .reason
        == "unknown_type");
}

TEST_CASE("未登记任务类型：GET 降级上报、整份保存保留、单项改参拒绝")
{
    using nlohmann::json;
    TempDir tmp;
    const auto file = tmp.path / "maaweb.json";
    cfg::ConfigStore store { file };
    REQUIRE(store.load_and_init().ok);
    std::unique_ptr<core::MaaCoreAdapter> adapter
        = std::make_unique<core::CoreStub>(core::CoreCallbacks { });
    tasks::TaskRunTracker tracker;
    TaskApiFixture fixture(tmp.path, store, adapter, tracker);
    auto& api = fixture.api;

    const json unknown_entry = json {
        { "type", "UserDataUpdate" },
        { "enabled", true },
        { "name", "更新数据" },
        { "params", { { "UpdateOperBox", true }, { "TriggerInterval", 2 } } },
    };
    const json queue = json::array({
        { { "type", "StartUp" } },
        unknown_entry,
        { { "type", "Fight" }, { "params", { { "stage", "1-7" } } } },
    });
    REQUIRE(store.apply_task_queue(queue).ok);

    // GET /api/tasks 不再 500：未知条目原样返回并单独上报。
    const auto read = api.get_tasks();
    REQUIRE(read.status == 200);
    const json body = json::parse(read.body);
    CHECK(body.at("unknown_entries")
        == json::array({ json { { "index", 1 }, { "type", "UserDataUpdate" } } }));
    CHECK(body.at("queue").at(1) == unknown_entry);

    // 整份保存：未知条目保留，已知条目照常规范化。
    json edited = body.at("queue");
    edited[2]["params"]["times"] = 3;
    const auto saved = api.put_tasks(json { { "queue", edited } }.dump());
    REQUIRE(saved.status == 200);
    const json saved_body = json::parse(saved.body);
    CHECK(saved_body.at("unknown_entries") == body.at("unknown_entries"));
    CHECK(saved_body.at("queue").at(1) == unknown_entry);
    const json on_disk = json::parse(read_text(file)).at("task_queue");
    CHECK(on_disk.at(1) == unknown_entry);
    CHECK(on_disk.at(2).at("params").at("times") == 3);

    // 单项改参：未知类型没有字段表可校验，直接拒绝且不落盘。
    const auto single = api.put_task_params(1, R"({"params":{"UpdateDepot":true}})");
    CHECK(single.status == 400);
    const json single_body = json::parse(single.body);
    CHECK(single_body.at("error") == "invalid_task_entry");
    CHECK(single_body.at("params").at("index") == 1);
    CHECK(single_body.at("params").at("field") == "type");
    CHECK(single_body.at("params").at("reason") == "unknown_type");
    CHECK(json::parse(read_text(file)).at("task_queue").at(1) == unknown_entry);

    // 整份配置同样保留未知条目（导入 WPF 队列不被整份拒绝）。
    auto doc = store.document();
    doc["task_queue"] = queue;
    REQUIRE(api.put_config(doc.dump()).status == 200);
    CHECK(store.document().at("task_queue").at(1) == unknown_entry);

    // 显式移除后不再上报。
    json removed = queue;
    removed.erase(1);
    const auto cleaned = api.put_tasks(json { { "queue", removed } }.dump());
    REQUIRE(cleaned.status == 200);
    CHECK(json::parse(cleaned.body).at("unknown_entries") == json::array());
    CHECK(json::parse(api.get_tasks().body).at("queue").size() == 2);
}

TEST_CASE("Recruit：队列和配置保存 GUI，单项热更新仅下发参数并清除冲突缓存")
{
    using nlohmann::json;
    struct ParamStub : core::CoreStub {
        using CoreStub::CoreStub;
        std::vector<json> calls;
        bool running() const override { return true; }
        bool set_task_params(core::TaskId, const json& params) override
        {
            calls.push_back(params);
            return true;
        }
    };
    TempDir tmp;
    const auto file = tmp.path / "maaweb.json";
    cfg::ConfigStore store { file };
    REQUIRE(store.load_and_init().ok);
    json params = { { "select", { 4 } }, { "confirm", { 3, 4 } }, { "first_tags", json::array() },
        { "level3_recruitment_permit_reserve", 0 }, { "recruitment_time", { { "3", 460 } } } };
    json queue = json::array({ { { "type", "Recruit" }, { "enabled", true }, { "params", params } } });
    REQUIRE(store.apply_task_queue(queue).ok);
    std::unique_ptr<core::MaaCoreAdapter> adapter = std::make_unique<ParamStub>(core::CoreCallbacks { });
    auto& stub = static_cast<ParamStub&>(*adapter);
    tasks::TaskRunTracker tracker;
    tracker.register_active_tasks({ { 0, "Recruit", 11, "running" } });
    TaskApiFixture fixture(tmp.path, store, adapter, tracker);
    auto& api = fixture.api;

    auto& cache = queue[0]["gui"]["recruit"];
    cache["disabled_first_tags"] = { "输出" };
    const auto batch = api.put_tasks(json { { "queue", queue } }.dump());
    REQUIRE(batch.status == 200);
    CHECK(json::parse(batch.body)["live_indices"] == json::array());
    CHECK(json::parse(api.get_tasks().body)["queue"] == queue);
    cache["disabled_level3_recruitment_permit_reserve"] = 8;
    auto doc = store.document();
    doc["task_queue"] = queue;
    REQUIRE(api.put_config(doc.dump()).status == 200);
    CHECK(stub.calls.empty());
    CHECK(json::parse(read_text(file))["task_queue"] == queue);

    params["first_tags"] = { "治疗" };
    const auto single = api.put_task_params(0, json { { "params", params } }.dump());
    REQUIRE(single.status == 200);
    cache.erase("disabled_first_tags");
    CHECK(json::parse(single.body)["entry"]["gui"]["recruit"] == cache);
    params["server"] = "CN";
    CHECK(stub.calls == std::vector<json> { params });
    CHECK(json::parse(read_text(file))["task_queue"][0]["gui"]["recruit"] == cache);
}

TEST_CASE("Recruit：本轮一次性加急在热更新与回滚中保持，不写入配置")
{
    using nlohmann::json;
    struct ParamStub : core::CoreStub {
        using CoreStub::CoreStub;
        std::vector<json> calls;
        bool running() const override { return true; }
        bool set_task_params(core::TaskId, const json& params) override
        {
            calls.push_back(params);
            return true;
        }
    };
    TempDir tmp;
    const auto file = tmp.path / "maaweb.json";
    cfg::ConfigStore store { file };
    REQUIRE(store.load_and_init().ok);
    json queue = json::array({ { { "type", "Recruit" }, { "enabled", true },
        { "params", { { "select", { 4 } }, { "confirm", { 3, 4 } }, { "times", 4 } } } } });
    REQUIRE(store.apply_task_queue(queue).ok);
    std::unique_ptr<core::MaaCoreAdapter> adapter = std::make_unique<ParamStub>(core::CoreCallbacks { });
    auto& stub = static_cast<ParamStub&>(*adapter);
    tasks::TaskRunTracker tracker;
    tasks::ActiveTaskInfo info;
    info.index = 0;
    info.type = "Recruit";
    info.task_id = 11;
    info.status = "running";
    info.expedite_once = true;
    tracker.register_active_tasks({ info });
    TaskApiFixture fixture(tmp.path, store, adapter, tracker);
    auto& api = fixture.api;

    const auto reply = api.put_task_params(0, R"({"params":{"select":[4],"confirm":[3,4],"times":2}})");
    REQUIRE(reply.status == 200);
    REQUIRE(stub.calls.size() == 1);
    CHECK(stub.calls[0].at("expedite") == true);
    CHECK(stub.calls[0].at("server") == "CN");
    CHECK(store.document().at("task_queue").at(0).at("params").at("times") == 2);
    CHECK_FALSE(store.document().at("task_queue").at(0).at("params").contains("expedite"));

    const json entry = store.document().at("task_queue").at(0);
    auto next = entry;
    next["params"]["times"] = 3;
    {
        tasks::LiveParamUpdates updates;
        REQUIRE_FALSE(updates.apply_one(
            stub, tracker, 0, next, entry.at("params"), "Official"));
    }
    REQUIRE(stub.calls.size() == 3);
    CHECK(stub.calls[1].at("times") == 3);
    CHECK(stub.calls[1].at("expedite") == true);
    CHECK(stub.calls[2].at("times") == 2);
    CHECK(stub.calls[2].at("expedite") == true);
}

TEST_CASE("队列热更新：下发被拒或写盘失败时补偿已受理的改动")
{
    using nlohmann::json;
    using Calls = std::vector<std::pair<core::TaskId, json>>;
    struct ParamStub : core::CoreStub {
        using CoreStub::CoreStub;
        Calls calls;
        bool reject_rollback = false;
        bool running() const override { return true; }
        bool set_task_params(core::TaskId id, const json& params) override
        {
            calls.emplace_back(id, params);
            return id != 23 && !(reject_rollback && id == 21 && params.at("stage") == "CE");
        }
    };
    TempDir tmp;
    const auto file = tmp.path / "maaweb.json";
    // 旧文件保留缺省 enabled 和旧关卡名，补偿使用规范化后的旧参数。
    auto before = maaweb::test::make_doc("127.0.0.1", 9527, "token");
    before["game"]["client_type"] = "YoStarEN";
    auto& queue = before["task_queue"];
    queue = json(5, { { "type", "Fight" }, { "params", { { "stage", "LS-6" } } } });
    queue[2]["params"]["stage"] = "CE-6";
    write_text(file, before.dump());
    cfg::ConfigStore store { file };
    REQUIRE(store.load_and_init().ok);

    std::unique_ptr<core::MaaCoreAdapter> adapter = std::make_unique<ParamStub>(core::CoreCallbacks { });
    auto& stub = static_cast<ParamStub&>(*adapter);
    tasks::TaskRunTracker tracker;
    tracker.register_active_tasks({ { 0, "Fight", 11 }, { 1, "Fight", 17, "running" },
        { 2, "Fight", 21 }, { 3, "Fight", 23 }, { 4, "Fight", 25 } });
    TaskApiFixture fixture(tmp.path, store, adapter, tracker);
    auto& api = fixture.api;

    auto incoming = before;
    auto& next = incoming["task_queue"];
    next[1]["params"] = next[2]["params"] = { { "stage", "1-7" }, { "times", 2 } };
    const json first_old = { { "stage", "LS" }, { "client_type", "YoStarEN" }, { "server", "US" } };
    auto second_old = first_old;
    second_old["stage"] = "CE";
    const json new_params = { { "stage", "1-7" }, { "times", 2 },
        { "client_type", "YoStarEN" }, { "server", "US" } };

    const auto check_unchanged = [&] {
        CHECK(store.document() == before);
        CHECK(json::parse(read_text(file)) == before);
    };
    SUBCASE("整份配置末条校验失败时不下发前面的改动")
    {
        next.back()["params"] = false;
        const auto reply = api.put_config(incoming.dump());
        CHECK(reply.status == 400);
        CHECK(json::parse(reply.body).at("params").at("index") == 4);
        CHECK(stub.calls.empty());
        check_unchanged();
    }
    SUBCASE("整份配置只下发变化项，派生字段不回写")
    {
        next[1]["params"]["server"] = "CN";
        const auto reply = api.put_config(incoming.dump());
        REQUIRE(reply.status == 200);
        CHECK(stub.calls == Calls { { 17, new_params }, { 21, new_params } });
        const auto saved = json::parse(reply.body);
        CHECK(saved.at("live_indices") == json::array({ 1, 2 }));
        CHECK(saved.at("config") == store.document());
        CHECK(saved.at("config") == json::parse(read_text(file)));
        CHECK_FALSE(saved.at("config").at("task_queue").at(1).at("params").contains("server"));
    }
    SUBCASE("本轮选关和临时碎石在热更新与补偿中保持不变")
    {
        auto current = tasks::validate_task_queue(queue).normalized;
        auto& entry = current[1];
        entry["gui"]["fight"] = { { "stage_plan", { "CE", "1-7" } }, { "use_optional_stage", true } };
        entry["params"]["stage"] = "CE";
        entry["params"]["medicine"] = 5;
        const auto catalog = json::parse(R"({"day_of_week":1,"stages":[{"value":"CE","status":"closed_today"}],"activities":[]})");
        const auto run = tasks::resolve_fight(entry, catalog, json::object(), 2);
        tracker.register_active_tasks({ { 1, "Fight", 17, "running", run.decision(entry.at("params")) } });
        REQUIRE(store.apply_task_queue(current).ok);
        auto changed = entry.at("params");
        changed["times"] = 3;
        auto other = changed;
        other["stage"] = "AP";
        CHECK(api.put_task_params(1, json { { "params", other } }.dump()).status == 409);
        other.erase("stage");
        CHECK(api.put_task_params(1, json { { "params", other } }.dump()).status == 409);
        CHECK(stub.calls.empty());
        {
            tasks::LiveParamUpdates updates;
            auto incoming_entry = entry;
            incoming_entry["params"] = changed;
            REQUIRE_FALSE(updates.apply_one(stub, tracker, 1, incoming_entry, entry.at("params"), "YoStarEN"));
        }
        REQUIRE(stub.calls.size() == 2);
        CHECK(stub.calls[0].second.at("times") == 3);
        CHECK_FALSE(stub.calls[1].second.contains("times"));
        for (const auto& [id, params] : stub.calls) {
            CHECK(id == 17);
            CHECK(params.at("stage") == "1-7");
            CHECK(params.at("medicine") == 999);
            CHECK(params.at("stone") == 2);
        }
        CHECK(api.put_task_params(1, json { { "params", changed } }.dump()).status == 200);
        CHECK(store.document().at("task_queue").at(1).at("params") == changed);
    }
    SUBCASE("批量中途拒绝：逆序恢复已受理项，回滚失败不覆盖原错误")
    {
        stub.reject_rollback = true;
        next[3]["params"] = next[4]["params"] = next[1]["params"];
        const auto reply = api.put_tasks(json { { "queue", next } }.dump());
        CHECK(reply.status == 409);
        const json expected = { { "error", "task_params_rejected" },
            { "params", { { "index", 3 }, { "type", "Fight" } } } };
        CHECK(json::parse(reply.body) == expected);
        const Calls expected_calls { { 17, new_params }, { 21, new_params }, { 23, new_params },
            { 21, second_old }, { 17, first_old } };
        CHECK(stub.calls == expected_calls);
        check_unchanged();
    }
    SUBCASE("写盘失败：单条、整队、整份配置均补偿，错误体不含内部详情")
    {
        // 让备份写入失败，同时保留可读的原配置。
        std::filesystem::remove(file.string() + ".bak");
        REQUIRE(std::filesystem::create_directory(file.string() + ".bak"));
        const auto check_failure = [&](const http::ApiReply& reply, const Calls& expected) {
            CHECK(reply.status == 500);
            CHECK(json::parse(reply.body) == json::parse(R"({"error":"config_write_failed"})"));
            CHECK(stub.calls == expected);
            check_unchanged();
            stub.calls.clear();
        };
        check_failure(api.put_task_params(1, json { { "params", next[1]["params"] } }.dump()),
            { { 17, new_params }, { 17, first_old } });
        const Calls batch { { 17, new_params }, { 21, new_params }, { 21, second_old }, { 17, first_old } };
        check_failure(api.put_tasks(json { { "queue", next } }.dump()), batch);
        check_failure(api.put_config(incoming.dump()), batch);
    }
    SUBCASE("单条参数未变也下发，批量仅下发变化项，成功后不回滚")
    {
        const auto single = api.put_task_params(1, R"({"params":{"stage":"LS-6"}})");
        REQUIRE(single.status == 200);
        CHECK(json::parse(single.body).at("live") == true);
        const auto batch = api.put_tasks(json { { "queue", next } }.dump());
        REQUIRE(batch.status == 200);
        CHECK(json::parse(batch.body).at("live_indices") == json::array({ 1, 2 }));
        CHECK(stub.calls == Calls { { 17, first_old }, { 17, new_params }, { 21, new_params } });
        CHECK(store.document().at("task_queue").at(1).at("params") == next[1]["params"]);
    }
}

TEST_CASE("禁用项单次运行：三条改参路径共用锁定检查，普通参数仅保存")
{
    using nlohmann::json;
    struct ParamStub : core::CoreStub {
        using CoreStub::CoreStub;
        std::vector<json> calls;
        bool running() const override { return true; }
        bool set_task_params(core::TaskId, const json& params) override
        {
            calls.push_back(params);
            return true;
        }
    };
    TempDir tmp;
    const auto file = tmp.path / "maaweb.json";
    cfg::ConfigStore store { file };
    REQUIRE(store.load_and_init().ok);
    const json raw_queue = json::array({ {
        { "type", "Fight" },
        { "enabled", false },
        { "params", { { "stage", "1-7" }, { "times", 2 } } },
        { "gui", { { "fight", { { "weekly_schedule", { 1 } } } } } },
    } });
    const auto validated = tasks::validate_task_queue(raw_queue);
    REQUIRE(validated.ok);
    REQUIRE(store.apply_task_queue(validated.normalized).ok);
    const json stored_queue = store.document().at("task_queue");

    std::unique_ptr<core::MaaCoreAdapter> adapter = std::make_unique<ParamStub>(core::CoreCallbacks { });
    auto& stub = static_cast<ParamStub&>(*adapter);
    tasks::TaskRunTracker tracker;
    tasks::FightRun run;
    run.stage = "1-7";
    run.locked = { { "stage", "1-7" }, { "weekly_schedule", { 1 } } };
    tracker.register_active_tasks({ { 0, "Fight", 17, "running", run.decision(stored_queue[0].at("params")) } });
    TaskApiFixture fixture(tmp.path, store, adapter, tracker);
    auto& api = fixture.api;

    const json before = store.document();
    const auto rejected = [&](const http::ApiReply& reply) {
        CHECK(reply.status == 409);
        CHECK(json::parse(reply.body).at("error") == "task_params_rejected");
        CHECK(store.document() == before);
        CHECK(json::parse(read_text(file)) == before);
    };

    auto locked = stored_queue;
    locked[0]["gui"]["fight"]["weekly_schedule"] = { 1, 2 };
    rejected(api.put_tasks(json { { "queue", locked } }.dump()));

    locked = stored_queue;
    locked[0]["params"]["times"] = 3;
    locked[0]["gui"]["fight"]["weekly_schedule"] = { 1, 2 };
    rejected(api.put_tasks(json { { "queue", locked } }.dump()));

    auto doc = store.document();
    doc["task_queue"] = locked;
    rejected(api.put_config(doc.dump()));

    const json locked_params = { { "stage", "CE-6" }, { "times", 2 } };
    rejected(api.put_task_params(0, json { { "params", locked_params } }.dump()));
    CHECK(stub.calls.empty());

    const json saved_params = { { "stage", "1-7" }, { "times", 4 } };
    const auto single = api.put_task_params(0, json { { "params", saved_params } }.dump());
    REQUIRE(single.status == 200);
    CHECK(json::parse(single.body).at("live") == false);
    CHECK(store.document().at("task_queue").at(0).at("params") == saved_params);
    CHECK(stub.calls.empty());

    auto batch_queue = store.document().at("task_queue");
    batch_queue[0]["params"]["times"] = 5;
    const auto batch = api.put_tasks(json { { "queue", batch_queue } }.dump());
    REQUIRE(batch.status == 200);
    CHECK(json::parse(batch.body).at("live_indices") == json::array());
    CHECK(store.document().at("task_queue").at(0).at("params").at("times") == 5);
    CHECK(stub.calls.empty());

    auto config_doc = store.document();
    config_doc["task_queue"][0]["params"]["times"] = 6;
    const auto config_saved = api.put_config(config_doc.dump());
    REQUIRE(config_saved.status == 200);
    CHECK(json::parse(config_saved.body).at("live_indices") == json::array());
    CHECK(store.document().at("task_queue").at(0).at("params").at("times") == 6);
    CHECK(stub.calls.empty());
}

TEST_CASE("Fight：旧关卡迁移、手动保留编号、GUI 与原始参数冲突")
{
    using Json = nlohmann::json;
    Json entry = Json::parse(R"({
        "type":"Fight","params":{"stage":"CE-6","stone":2,"expiring_medicine":1,
        "drops":{"30013":5,"30012":4},"stage_plan":[],"future":3},
        "gui":{"fight":{"stage_plan":["AP-5","LS-6","CA-5","AP-5","SK-5","CE-4"],
        "inventory_target":{"id":"30013","count":100},"future":42}}})");
    const auto checked = tasks::validate_task_entry(entry);
    REQUIRE(checked.ok);
    const auto& gui = checked.normalized.at("gui").at("fight");
    CHECK(gui.at("stage_plan") == Json::array({ "CE", "LS", "CA", "AP", "SK", "CE-4" }));
    CHECK(gui.at("allow_use_stone_save") == true);
    CHECK(gui.at("future") == 42);
    CHECK_FALSE(gui.contains("inventory_target"));
    CHECK(checked.normalized.at("params") == Json::parse(R"({"stage":"CE","stone":2,"medicine_expire_days":2,"drops":{"30013":5,"30012":4},"future":3})"));
    entry["gui"]["fight"]["is_stage_manually"] = true;
    const auto manual = tasks::validate_task_entry(entry);
    REQUIRE(manual.ok);
    CHECK(manual.normalized.at("params").at("stage") == "CE-6");
    CHECK(manual.normalized.at("gui").at("fight").at("stage_plan").at(1) == "LS-6");
    for (const auto* bad : { R"({"weekly_schedule":[0]})", R"({"weekly_schedule":[1.5]})",
             R"({"inventory_target":{"id":"","count":1}})", R"({"stage_plan":[]})",
             R"({"stage_plan":[1]})", R"({"allow_use_stone_save":false})",
             R"({"stage_reset_mode":"unknown"})", R"({"annihilation_stage":"1-7"})" }) {
        entry["params"].erase("drops");
        entry["gui"]["fight"] = Json::parse(bad);
        CHECK_FALSE(tasks::validate_task_entry(entry).ok);
    }
}

TEST_CASE("Fight：规范化幂等，迁移与碎石状态确定后清理冲突缓存")
{
    using Json = nlohmann::json;
    const auto normalized = [](const Json& entry) {
        const auto first = tasks::validate_task_entry(entry);
        REQUIRE(first.ok);
        const auto second = tasks::validate_task_entry(first.normalized);
        REQUIRE(second.ok);
        CHECK(second.normalized == first.normalized);
        return first.normalized;
    };

    // 旧临期药字段迁移出有效值后，同轮清理停用缓存。
    CHECK(normalized(Json::parse(R"({
        "type":"Fight","params":{"stage":"1-7","expiring_medicine":1},
        "gui":{"fight":{"disabled_medicine_expire_days":5,"future":7}}})"))
        == Json::parse(R"({
        "type":"Fight","enabled":true,"params":{"stage":"1-7","medicine_expire_days":2},
        "gui":{"fight":{"future":7}}})"));

    // 旧字段与显式新字段并存时显式值优先，并清理缓存。
    CHECK(normalized(Json::parse(R"({
        "type":"Fight","params":{"stage":"1-7","expiring_medicine":1,"medicine_expire_days":4},
        "gui":{"fight":{"disabled_medicine_expire_days":5,"future":7}}})"))
        == Json::parse(R"({
        "type":"Fight","enabled":true,"params":{"stage":"1-7","medicine_expire_days":4},
        "gui":{"fight":{"future":7}}})"));

    // 关闭临期药迁移结果仍为默认值，保留停用缓存。
    CHECK(normalized(Json::parse(R"({
        "type":"Fight","params":{"stage":"1-7","expiring_medicine":0},
        "gui":{"fight":{"disabled_medicine_expire_days":5}}})"))
        == Json::parse(R"({
        "type":"Fight","enabled":true,"params":{"stage":"1-7","medicine_expire_days":0},
        "gui":{"fight":{"disabled_medicine_expire_days":5}}})"));

    // 关闭碎石后先清理 before_stone_medicine，再按有效药量清理停用缓存。
    CHECK(normalized(Json::parse(R"({
        "type":"Fight","params":{"stage":"1-7","medicine":3,"stone":0},
        "gui":{"fight":{"before_stone_medicine":2,"disabled_medicine":5,"future":42}}})"))
        == Json::parse(R"({
        "type":"Fight","enabled":true,"params":{"stage":"1-7","medicine":3,"stone":0},
        "gui":{"fight":{"future":42}}})"));

    // 碎石仍启用时保留 before_stone_medicine 与药量停用缓存。
    CHECK(normalized(Json::parse(R"({
        "type":"Fight","params":{"stage":"1-7","medicine":999,"stone":2},
        "gui":{"fight":{"before_stone_medicine":2,"disabled_medicine":5,"future":42}}})"))
        == Json::parse(R"({
        "type":"Fight","enabled":true,"params":{"stage":"1-7","medicine":999,"stone":2},
        "gui":{"fight":{"before_stone_medicine":2,"disabled_medicine":5,"future":42,"allow_use_stone_save":true}}})"));
}

TEST_CASE("Fight：整队和整份配置保存规范化结果并稳定回读")
{
    using nlohmann::json;
    TempDir tmp;
    const auto file = tmp.path / "maaweb.json";
    cfg::ConfigStore store { file };
    REQUIRE(store.load_and_init().ok);
    std::unique_ptr<core::MaaCoreAdapter> adapter = std::make_unique<core::CoreStub>(core::CoreCallbacks { });
    tasks::TaskRunTracker tracker;
    TaskApiFixture fixture(tmp.path, store, adapter, tracker);
    auto& api = fixture.api;

    const json raw_queue = json::parse(R"([{
        "type":"Fight","enabled":true,
        "params":{"stage":"1-7","expiring_medicine":1},
        "gui":{"fight":{"disabled_medicine_expire_days":5,"future":7}}},
        {"type":"Award"}])");
    const auto validated = tasks::validate_task_queue(raw_queue);
    REQUIRE(validated.ok);
    REQUIRE(tasks::validate_task_queue(validated.normalized).normalized == validated.normalized);

    const auto batch = api.put_tasks(json { { "queue", raw_queue } }.dump());
    REQUIRE(batch.status == 200);
    CHECK(json::parse(api.get_tasks().body).at("queue") == validated.normalized);
    CHECK(json::parse(read_text(file)).at("task_queue") == validated.normalized);

    auto doc = store.document();
    doc["task_queue"] = raw_queue;
    REQUIRE(api.put_config(doc.dump()).status == 200);
    CHECK(store.document().at("task_queue") == validated.normalized);
    CHECK(json::parse(api.get_tasks().body).at("queue") == validated.normalized);
    CHECK(json::parse(read_text(file)).at("task_queue") == validated.normalized);
}

TEST_CASE("StartUp：任务队列 API 按全局连接模式与客户端清理账号字段")
{
    using nlohmann::json;
    TempDir tmp;
    const auto file = tmp.path / "maaweb.json";
    const json startup = json::parse(R"({
        "type":"StartUp","enabled":true,
        "params":{"account_name":"  acc  ","start_game_enabled":true,
          "AccountSwitchEnabled":true,"future_key":7},
        "gui":{"startup":{"account_switch_enabled":true},"future":1}})");
    const auto queue = json::array({ startup });

    auto stale = maaweb::test::make_doc("127.0.0.1", 9527, "token");
    stale["connection"]["config"] = "PC";
    stale["task_queue"] = queue;
    write_text(file, stale.dump());
    cfg::ConfigStore store { file };
    REQUIRE(store.load_and_init().ok);
    std::unique_ptr<core::MaaCoreAdapter> adapter = std::make_unique<core::CoreStub>(core::CoreCallbacks { });
    tasks::TaskRunTracker tracker;
    TaskApiFixture fixture(tmp.path, store, adapter, tracker);
    auto& api = fixture.api;

    // GET 按当前全局设置清理旧配置，不改写原文。
    const auto read = json::parse(api.get_tasks().body).at("queue").at(0).at("params");
    CHECK_FALSE(read.contains("account_name"));
    CHECK(read.at("start_game_enabled") == false);
    CHECK(store.document() == stale);

    // PC 连接：清空账号名、强制不启动客户端；params 内 GUI 键剥离。
    auto doc = store.document();
    doc["connection"]["config"] = "PC";
    REQUIRE(api.put_config(doc.dump()).status == 200);
    auto saved = api.put_tasks(json { { "queue", queue } }.dump());
    REQUIRE(saved.status == 200);
    const auto pc_params = json::parse(saved.body).at("queue").at(0).at("params");
    CHECK_FALSE(pc_params.contains("account_name"));
    CHECK(pc_params.at("start_game_enabled") == false);
    CHECK(pc_params.at("future_key") == 7);
    CHECK_FALSE(pc_params.contains("AccountSwitchEnabled"));
    CHECK(json::parse(api.get_tasks().body).at("queue").at(0).at("gui").at("startup").at("account_switch_enabled") == true);

    // 切回普通连接 + 不支持账号切换的客户端：保留 start_game_enabled，仍清账号名。
    doc = store.document();
    doc["connection"]["config"] = "General";
    doc["game"]["client_type"] = "YoStarJP";
    REQUIRE(api.put_config(doc.dump()).status == 200);
    saved = api.put_tasks(json { { "queue", queue } }.dump());
    REQUIRE(saved.status == 200);
    const auto jp_params = json::parse(saved.body).at("queue").at(0).at("params");
    CHECK_FALSE(jp_params.contains("account_name"));
    CHECK(jp_params.at("start_game_enabled") == true);
    CHECK(jp_params.at("future_key") == 7);

    // 支持账号切换的客户端：trim 后保存，显式关闭开关时保留输入但不影响保存。
    doc = store.document();
    doc["game"]["client_type"] = "Official";
    REQUIRE(api.put_config(doc.dump()).status == 200);
    saved = api.put_tasks(json { { "queue", queue } }.dump());
    REQUIRE(saved.status == 200);
    const auto official_entry = json::parse(saved.body).at("queue").at(0);
    CHECK(official_entry.at("params").at("account_name") == "acc");
    CHECK(official_entry.at("params").at("start_game_enabled") == true);

    // 单项改参同样按上下文规范化。
    const auto single = api.put_task_params(0, json { { "params", { { "account_name", "  y  " }, { "start_game_enabled", true } } } }.dump());
    REQUIRE(single.status == 200);
    CHECK(json::parse(single.body).at("entry").at("params").at("account_name") == "y");
}

TEST_CASE("Fight：候选、排班、库存快照、临期药和运行中派生参数")
{
    using Json = nlohmann::json;
    Json entry = Json::parse(R"({"type":"Fight","params":{"stage":"CE","medicine":3,"medicine_expire_days":2},
        "gui":{"fight":{"use_optional_stage":true,"stage_plan":["CE","ZZ-2","Annihilation"],
        "use_custom_annihilation":true,"annihilation_stage":"Chernobog@Annihilation",
        "use_weekly_schedule":true,"weekly_schedule":[1],"use_expire_medicine_for_activity":true,
        "inventory_target":{"id":"30013","count":100}}}})");
    auto& gui = entry["gui"]["fight"];
    Json catalog = Json::parse(R"({"day_of_week":1,"now":1000,"activities":[{"status":"open","expire_at":172801000}],
        "stages":[{"value":"CE","status":"closed_today","activity_id":null},{"value":"ZZ-2","activity_id":"Z","status":"expired"},
        {"value":"UR-1","activity_id":"U","status":"open"}]})");
    Json depot = { { "available", true }, { "items", { { "30013", 36 } } } };
    auto resolve = [&] { return tasks::resolve_fight(entry, catalog, depot, 2); };
    CHECK(resolve().stage == "Chernobog@Annihilation");
    CHECK(resolve().activity_days == 0);
    gui["stage_reset_mode"] = "current";
    CHECK(resolve().stage.empty());
    gui["is_stage_manually"] = true;
    gui["stage_plan"] = Json::array({ "ce-4", "ssreopen-ur", "1-7" });
    CHECK(resolve().stage == "SSReopen-UR");
    gui["stage_plan"][1] = "ur-5";
    CHECK(resolve().stage == "UR-5");
    gui["stage_plan"] = Json::array({ "ce-4", "ZX-5" });
    CHECK(resolve().skip == "fight_skipped_no_open_stage");
    catalog["stages"][0]["status"] = "open";
    catalog["activities"][0]["expire_at"] = 172800999;
    auto run = resolve();
    CHECK(run.stage == "CE-4");
    CHECK(run.activity_days == 7);
    auto params = entry.at("params");
    run.apply(params);
    CHECK(params == Json::parse(R"({"stage":"CE-4","medicine":999,"stone":2,"medicine_expire_days":7,"drops":{"30013":64}})"));
    CHECK(run.accepts(entry));
    entry["params"]["times"] = 5;
    CHECK(run.accepts(entry));
    gui["inventory_target"]["count"] = 101;
    CHECK_FALSE(run.accepts(entry));
    gui["inventory_target"]["count"] = 100;
    catalog["day_of_week"] = 7;
    CHECK(resolve().skip == "fight_skipped_weekly_schedule");
    gui["weekly_schedule"].push_back(7);
    params = entry.at("params");
    resolve().apply(params);
    CHECK(params.at("medicine_expire_days") == 2);
    gui["use_expire_medicine_for_activity"] = false;
    CHECK(resolve().activity_days == 0);
    depot["items"]["30013"] = 100;
    CHECK(resolve().skip == "fight_inventory_enough");
    depot["items"].erase("30013");
    CHECK(resolve().drops.at("30013") == 100);
    depot["available"] = false;
    CHECK(resolve().skip == "fight_inventory_unavailable");
    CHECK(run.drops.at("30013") == 64);
}

TEST_CASE("执行记录：PUT 拒绝伪造来源，插入同类型副本与重排时按来源下标保留原记录")
{
    using Json = nlohmann::json;
    namespace schedule = maaweb::webui::schedule;
    TempDir tmp;
    cfg::ConfigStore store(tmp.path / "maaweb.json");
    REQUIRE(store.load_and_init().ok);
    std::unique_ptr<core::MaaCoreAdapter> adapter;
    tasks::TaskRunTracker tracker;
    TaskApiFixture fixture(tmp.path, store, adapter, tracker);
    auto& api = fixture.api;
    const auto day = schedule::make_record(schedule::RecordPeriod::Day, 1798853400000LL, "Official");
    const Json first = { { "credit_fight", day } };
    const Json second = { { "visit_friends", day } };
    auto queue = Json::parse(R"([
        {"type":"Mall","gui":{"mall":{"future":42}}},
        {"type":"Mall"},
        {"type":"Award"}
    ])");
    queue[1]["gui"]["mall"]["records"] = first;
    const auto added = api.put_tasks(Json { { "queue", queue } }.dump());
    REQUIRE(added.status == 200);
    CHECK_FALSE(Json::parse(added.body).at("queue").at(1).contains("gui"));
    REQUIRE(store.apply_task_records(0, first));
    REQUIRE(store.apply_task_records(1, second));
    const auto original = store.document();
    const auto& old = original.at("task_queue");
    queue = Json::array({ old[0], old[0], old[2], old[1] });
    queue[1]["name"] = "Mall (2)";
    const auto put = [&](const Json& indices) {
        return api.put_tasks(Json { { "queue", queue }, { "source_indices", indices } }.dump());
    };
    for (const auto& invalid : Json::parse(R"([null,{},[0],[0,0,2,1],[0,null,1,2],
             [0,null,2,3],[0,null,2,-1],[0,null,2,"1"],[0,null,2,true]])")) {
        const auto reply = put(invalid);
        CHECK(reply.status == 400);
        CHECK(Json::parse(reply.body).at("error") == "invalid_task_queue");
        CHECK(store.document() == original);
    }
    const auto copied = put({ 0, nullptr, 2, 1 });
    REQUIRE(copied.status == 200);
    const auto saved = Json::parse(copied.body).at("queue");
    CHECK(saved[0] == old[0]);
    CHECK(saved[1]["gui"]["mall"] == Json { { "future", 42 } });
    CHECK(saved[3] == old[1]);
    CHECK(saved == store.document().at("task_queue"));
    queue = Json::array({ saved[3], saved[0] });
    REQUIRE(put({ 3, 0 }).status == 200);
    CHECK(store.document().at("task_queue") == queue);

    auto doc = store.document();
    doc["task_queue"][0] = { { "type", "Award" }, { "gui", { { "award", { { "records", first } } } } } };
    doc["task_queue"][1].erase("gui");
    const auto config = api.put_config(doc.dump());
    REQUIRE(config.status == 200);
    const auto result = Json::parse(config.body).at("config");
    CHECK_FALSE(result.at("task_queue").at(0).contains("gui"));
    CHECK(schedule::task_records(result.at("task_queue").at(1)) == first);
    CHECK(result == store.document());
}

TEST_CASE("执行记录：运行中热更新与提交之间收到完成记录，三种 PUT 响应与持久化均保留新值")
{
    using Json = nlohmann::json;
    namespace schedule = maaweb::webui::schedule;
    struct Stub : core::CoreStub {
        using CoreStub::CoreStub;
        std::function<void(const Json&)> on_set;
        bool running() const override { return true; }
        bool set_task_params(core::TaskId, const Json& params) override
        {
            on_set(params);
            return true;
        }
    };
    TempDir tmp;
    const auto file = tmp.path / "maaweb.json";
    cfg::ConfigStore store(file);
    REQUIRE(store.load_and_init().ok);
    auto stub = std::make_unique<Stub>(core::CoreCallbacks { });
    auto* recording = stub.get();
    std::unique_ptr<core::MaaCoreAdapter> adapter = std::move(stub);
    tasks::TaskRunTracker tracker;
    TaskApiFixture fixture(tmp.path, store, adapter, tracker);
    auto& api = fixture.api;
    auto queue = Json::parse(R"([{"type":"Mall","enabled":true,"params":{"credit_fight":true}}])");
    REQUIRE(store.apply_task_queue(queue).ok);
    const auto day = schedule::make_record(schedule::RecordPeriod::Day, 1798853400000LL, "Official");
    REQUIRE(store.apply_task_records(0, { { "credit_fight", day } }));
    queue = store.document().at("task_queue");
    const Json clock = { { "now", day.at("at_ms") }, { "client_type", "Official" } };
    const auto decision = tasks::evaluate_selection(queue, { }, clock, { }).at(0);
    tasks::RecordWriter writer(store, tracker);
    tasks::ActiveTaskInfo mall { 0, "Mall", 17, "pending", decision };
    mall.record_ids = store.snapshot_for_start().record_ids.at(0);
    tracker.register_active_tasks({ mall }, false, "Official");
    Json start = { { "action", "start" }, { "task_id", 17 }, { "task_chain", "Mall" } };
    REQUIRE(tracker.observe("task_chain", start));
    int calls = 0;
    recording->on_set = [&](const Json& params) {
        ++calls;
        CHECK(params == Json { { "credit_fight", false }, { "shopping", false } });
        writer.on_event("subtask", {
                                       { "task_id", 17 },
                                       { "task_chain", "Mall" },
                                       { "kind", "visit_completed" },
                                       { "ts", day.at("at_ms") },
                                       { "source", { { "msg", "SubTaskCompleted" }, { "subtask", "ProcessTask" } } },
                                   });
        writer.flush();
    };
    CHECK(api.put_tasks(Json { { "queue", queue }, { "source_indices", { nullptr } } }.dump()).status == 409);
    CHECK(api.put_task_params(0, R"({"params":{}})").status == 409);
    CHECK(calls == 0);
    queue[0]["params"]["shopping"] = false;
    queue[0]["gui"]["mall"]["records"] = "ignored";
    Json response;
    SUBCASE("整队")
    {
        const auto reply = api.put_tasks(Json { { "queue", queue } }.dump());
        REQUIRE(reply.status == 200);
        response = Json::parse(reply.body).at("queue");
    }
    SUBCASE("整份配置")
    {
        auto doc = store.document();
        doc["task_queue"] = queue;
        const auto reply = api.put_config(doc.dump());
        REQUIRE(reply.status == 200);
        response = Json::parse(reply.body).at("config").at("task_queue");
    }
    SUBCASE("单条参数")
    {
        const auto reply = api.put_task_params(0, Json { { "params", queue[0]["params"] } }.dump());
        REQUIRE(reply.status == 200);
        response = Json::array({ Json::parse(reply.body).at("entry") });
    }
    CHECK(calls == 1);
    queue[0]["gui"]["mall"]["records"] = { { "credit_fight", day }, { "visit_friends", day } };
    CHECK(response == queue);
    CHECK(store.document().at("task_queue") == queue);
    CHECK(Json::parse(read_text(file)).at("task_queue") == queue);
}
