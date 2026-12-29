// M3 tasks 注册表 / 队列模型契约测试（002 M3 doctest 要求）：
// 类型注册表完整性、字段级校验与未知字段透传、队列规范化（顺序/重复/空）、
// GET /api/tasks/types 描述符结构、ConfigStore::apply_task_queue 持久化语义与热更新。
#include "config/config_store.h"
#include "core/core_stub.h"
#include "http/http_api.h"
#include "tasks/queue_control.h"
#include "tasks/task_queue.h"
#include "tasks/task_registry.h"
#include "tasks/task_run_tracker.h"

#include <doctest/doctest.h>
#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <mutex>
#include <random>
#include <set>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace {

namespace tasks = maaweb::webui::tasks;
namespace core = maaweb::webui::core;
namespace cfg = maaweb::webui::config;
namespace http = maaweb::webui::http;

std::filesystem::path make_temp_dir()
{
    static int counter = 0;
    const auto dir = std::filesystem::temp_directory_path()
        / ("maaweb-tasks-test-" + std::to_string(std::random_device { }()) + "-"
            + std::to_string(++counter));
    std::filesystem::create_directories(dir);
    return dir;
}

struct TempDir {
    std::filesystem::path path;
    TempDir()
        : path(make_temp_dir())
    {
    }
    ~TempDir()
    {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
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

// ---- 注册表完整性 ----

TEST_CASE("task_types：20 个 core 发布类型，唯一、含 VideoRecognition、不含 Debug")
{
    const auto& types = tasks::task_types();
    CHECK(types.size() == 20);

    std::set<std::string> names;
    for (const auto& spec : types) {
        CHECK_FALSE(spec.type.empty());
        CHECK_FALSE(spec.label_key.empty());
        names.insert(std::string(spec.type));
    }
    CHECK(names.size() == types.size());

    CHECK(tasks::find_task_type("StartUp") != nullptr);
    CHECK(tasks::find_task_type("Fight") != nullptr);
    CHECK(tasks::find_task_type("VideoRecognition") != nullptr);
    CHECK(tasks::find_task_type("OperProgress") != nullptr);
    CHECK(tasks::find_task_type("Debug") == nullptr);
    CHECK(tasks::find_task_type("NotATask") == nullptr);
    CHECK(tasks::find_task_type("") == nullptr);
}

TEST_CASE("8 型带字段表，CloseDown 与其余 11 型 fields 为空（原始 JSON 对象编辑器）")
{
    const std::set<std::string> structured = {
        "StartUp", "Fight", "Award", "Mall", "Infrast", "Recruit", "Roguelike", "SwitchTheme"
    };
    for (const auto& spec : tasks::task_types()) {
        if (structured.contains(std::string(spec.type))) {
            CHECK_FALSE(spec.fields.empty());
        } else {
            CHECK(spec.fields.empty());
        }
    }
}

// ---- 描述符序列化（GET /api/tasks/types）----

TEST_CASE("describe_task_types：结构 / label_key / kind / default / enum / required")
{
    const nlohmann::json desc = tasks::describe_task_types();
    REQUIRE(desc.contains("types"));
    CHECK(desc.at("types").size() == 20);

    const auto* battle = find_field_in_desc(desc, "Fight", "medicine_expire_days");
    REQUIRE(battle != nullptr);
    CHECK(battle->at("kind") == "int");
    CHECK(battle->at("min") == 0);

    const auto* select = find_field_in_desc(desc, "Recruit", "select");
    REQUIRE(select != nullptr);
    CHECK(select->at("kind") == "json");
    CHECK(select->at("required") == true);

    const auto* mode = find_field_in_desc(desc, "Infrast", "mode");
    REQUIRE(mode != nullptr);
    CHECK(mode->at("kind") == "enum");
    CHECK(mode->at("values") == nlohmann::json::array({ 0, 10000, 20000 }));

    const auto* theme = find_field_in_desc(desc, "Roguelike", "theme");
    REQUIRE(theme != nullptr);
    CHECK(theme->at("kind") == "enum");
    CHECK(theme->at("default") == "Phantom");

    const auto* drones = find_field_in_desc(desc, "Infrast", "drones");
    REQUIRE(drones != nullptr);
    CHECK(drones->at("kind") == "enum");
    CHECK(drones->at("default") == "_NotUse");
    CHECK(drones->at("values") == nlohmann::json::array({ "_NotUse", "Money", "SyntheticJade",
                                      "CombatRecord", "PureGold", "OriginStone", "Chip" }));

    const auto* extra_tags_mode = find_field_in_desc(desc, "Recruit", "extra_tags_mode");
    REQUIRE(extra_tags_mode != nullptr);
    CHECK(extra_tags_mode->at("kind") == "enum");
    CHECK(extra_tags_mode->at("default") == 0);
    CHECK(extra_tags_mode->at("values") == nlohmann::json::array({ 0, 1, 2 }));

    const auto* preserve_tags = find_field_in_desc(desc, "Recruit", "preserve_tags");
    REQUIRE(preserve_tags != nullptr);
    CHECK(preserve_tags->at("kind") == "string_array");

    const auto* roguelike_mode = find_field_in_desc(desc, "Roguelike", "mode");
    REQUIRE(roguelike_mode != nullptr);
    CHECK(roguelike_mode->at("kind") == "enum");
    CHECK(roguelike_mode->at("default") == 0);
    CHECK(roguelike_mode->at("values")
        == nlohmann::json::array({ 0, 1, 4, 5, 6, 7, 10001, 20001, 30001, 30003 }));

    const auto* core_char_list = find_field_in_desc(desc, "Roguelike", "core_char_list");
    REQUIRE(core_char_list != nullptr);
    CHECK(core_char_list->at("kind") == "json");
    CHECK(core_char_list->at("default") == nlohmann::json::array());

    const auto* blackflow_rewards = find_field_in_desc(desc, "Roguelike", "blackflow_start_rewards");
    REQUIRE(blackflow_rewards != nullptr);
    CHECK(blackflow_rewards->at("kind") == "int");
    CHECK(blackflow_rewards->at("min") == 0);
    CHECK(blackflow_rewards->at("max") == 4095);

    const auto* switch_themes = find_field_in_desc(desc, "SwitchTheme", "themes");
    REQUIRE(switch_themes != nullptr);
    CHECK(switch_themes->at("kind") == "string_array");
    CHECK(switch_themes->at("default") == nlohmann::json::array());
    CHECK_FALSE(switch_themes->value("required", false));
    CHECK(switch_themes->at("runtime_editable") == false);

    const auto* pastage = find_field_in_desc(desc, "Fight", "stage");
    REQUIRE(pastage != nullptr);
    CHECK(pastage->at("runtime_editable") == false);
    const auto* patimes = find_field_in_desc(desc, "Fight", "times");
    REQUIRE(patimes != nullptr);
    CHECK(patimes->at("runtime_editable") == true);

    bool found_fight_label = false;
    bool found_sss_empty = false;
    for (const auto& item : desc.at("types")) {
        if (item.at("type") == "Fight") {
            CHECK(item.at("label_key") == "TaskQueue.Task.Fight");
            CHECK(item.at("runtime_params_supported") == true);
            found_fight_label = true;
        }
        if (item.at("type") == "SSSCopilot") {
            CHECK(item.at("fields").empty());
            CHECK(item.at("runtime_params_supported") == false);
            found_sss_empty = true;
        }
        if (item.at("type") == "Roguelike" || item.at("type") == "SwitchTheme") {
            CHECK(item.at("runtime_params_supported") == false);
        }
    }
    CHECK(found_fight_label);
    CHECK(found_sss_empty);

    // 全局派生字段不进入 descriptor（013 S1）
    CHECK(find_field_in_desc(desc, "StartUp", "client_type") == nullptr);
    CHECK(find_field_in_desc(desc, "CloseDown", "client_type") == nullptr);
    CHECK(find_field_in_desc(desc, "Fight", "client_type") == nullptr);
    CHECK(find_field_in_desc(desc, "Fight", "server") == nullptr);
    CHECK(find_field_in_desc(desc, "Recruit", "server") == nullptr);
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

TEST_CASE("name 可选：规范化 trim/去换行，空名省略；非字符串拒绝")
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
    {
        const auto r = tasks::validate_task_entry(
            nlohmann::json { { "type", "Fight" }, { "name", 42 } });
        CHECK_FALSE(r.ok);
        CHECK(r.field == "name");
        CHECK(r.reason == "invalid_type");
    }
}

TEST_CASE("条目结构错误：缺 type / 未知类型 / enabled 非布尔 / params 非对象 / 未知条目键")
{
    {
        const auto r = tasks::validate_task_entry(nlohmann::json::object());
        CHECK_FALSE(r.ok);
        CHECK(r.field == "type");
        CHECK(r.reason == "missing_field");
    }
    {
        const auto r = tasks::validate_task_entry(nlohmann::json { { "type", "" } });
        CHECK_FALSE(r.ok);
        CHECK(r.field == "type");
        CHECK(r.reason == "invalid_type");
    }
    {
        const auto r = tasks::validate_task_entry(nlohmann::json { { "type", "Nope" } });
        CHECK_FALSE(r.ok);
        CHECK(r.field == "type");
        CHECK(r.reason == "unknown_type");
    }
    {
        const auto r = tasks::validate_task_entry(
            nlohmann::json { { "type", "Fight" }, { "enabled", "yes" } });
        CHECK_FALSE(r.ok);
        CHECK(r.field == "enabled");
        CHECK(r.reason == "invalid_enabled");
    }
    {
        const auto r = tasks::validate_task_entry(
            nlohmann::json { { "type", "Fight" }, { "params", nlohmann::json::array() } });
        CHECK_FALSE(r.ok);
        CHECK(r.field == "params");
        CHECK(r.reason == "invalid_params_type");
    }
    {
        const auto r = tasks::validate_task_entry(nlohmann::json {
            { "type", "Fight" }, { "params", nlohmann::json::object() }, { "extra", 1 } });
        CHECK_FALSE(r.ok);
        CHECK(r.field == "extra");
        CHECK(r.reason == "invalid_field");
    }
}

TEST_CASE("SwitchTheme.themes：非必填数组，缺省规范化为 []（core set_params 要求键存在）")
{
    {
        const auto r = tasks::validate_task_entry(nlohmann::json { { "type", "SwitchTheme" } });
        REQUIRE(r.ok);
        CHECK(r.normalized.at("params").at("themes") == nlohmann::json::array());
    }
    {
        const auto r = tasks::validate_task_entry(nlohmann::json {
            { "type", "SwitchTheme" }, { "params", { { "themes", nlohmann::json::array() } } } });
        REQUIRE(r.ok);
        CHECK(r.normalized.at("params").at("themes") == nlohmann::json::array());
    }
    {
        const auto r = tasks::validate_task_entry(nlohmann::json {
            { "type", "SwitchTheme" },
            { "params", { { "themes", { "蚀雨", "蚀雨", "NightTheme" } } } } });
        REQUIRE(r.ok);
        CHECK(r.normalized.at("params").at("themes")
            == nlohmann::json({ "蚀雨", "蚀雨", "NightTheme" }));
    }
    for (const auto& bad : { nlohmann::json("x"), nlohmann::json::array({ 1 }) }) {
        const auto r = tasks::validate_task_entry(
            nlohmann::json { { "type", "SwitchTheme" }, { "params", { { "themes", bad } } } });
        CHECK_FALSE(r.ok);
        CHECK(r.field == "params.themes");
        CHECK(r.reason == "invalid_type");
    }
}

TEST_CASE("字段级校验：JSON 字段须匹配声明的数组或对象类型")
{
    using nlohmann::json;
    const auto check_invalid = [](const char* type, const json& params, const std::string& field) {
        CAPTURE(params);
        const auto r = tasks::validate_task_entry({ { "type", type }, { "params", params } });
        CHECK_FALSE(r.ok);
        CHECK(r.field == field);
        CHECK(r.reason == "invalid_type");
    };
    check_invalid("Recruit", { { "select", nullptr }, { "confirm", { 4 } } }, "params.select");
    check_invalid("Recruit", { { "select", { 4 } }, { "confirm", "x" } }, "params.confirm");
    check_invalid("Roguelike", { { "core_char_list", json::object() } }, "params.core_char_list");
    check_invalid("Fight", { { "drops", json::array() } }, "params.drops");
}

TEST_CASE("字段级校验：类型 / 枚举 / 范围 / 必填，未知字段透传")
{
    {
        const auto r = tasks::validate_task_entry(nlohmann::json {
            { "type", "Fight" }, { "params", { { "times", "many" } } } });
        CHECK_FALSE(r.ok);
        CHECK(r.field == "params.times");
        CHECK(r.reason == "invalid_type");
    }
    {
        const auto r = tasks::validate_task_entry(nlohmann::json {
            { "type", "Fight" }, { "params", { { "medicine_expire_days", -1 } } } });
        CHECK_FALSE(r.ok);
        CHECK(r.field == "params.medicine_expire_days");
        CHECK(r.reason == "invalid_range");
    }
    {
        const auto r = tasks::validate_task_entry(nlohmann::json {
            { "type", "Fight" }, { "params", { { "series", 11 } } } });
        CHECK_FALSE(r.ok);
        CHECK(r.field == "params.series");
        CHECK(r.reason == "invalid_range");
    }
    {
        const auto r = tasks::validate_task_entry(nlohmann::json {
            { "type", "Infrast" }, { "params", { { "mode", 123 } } } });
        CHECK_FALSE(r.ok);
        CHECK(r.field == "params.mode");
        CHECK(r.reason == "invalid_field");
    }
    {
        const auto r = tasks::validate_task_entry(nlohmann::json {
            { "type", "Infrast" },
            { "params", { { "facility", { "Power" } }, { "drones", "Unknown" } } } });
        CHECK_FALSE(r.ok);
        CHECK(r.field == "params.drones");
        CHECK(r.reason == "invalid_field");
    }
    {
        const auto r = tasks::validate_task_entry(nlohmann::json {
            { "type", "Infrast" },
            { "params", { { "facility", { "Power" } }, { "drones", "CombatRecord" } } } });
        CHECK(r.ok);
    }
    {
        const auto r = tasks::validate_task_entry(nlohmann::json {
            { "type", "Recruit" },
            { "params",
                { { "select", { 4 } }, { "confirm", { 4 } }, { "extra_tags_mode", 3 } } } });
        CHECK_FALSE(r.ok);
        CHECK(r.field == "params.extra_tags_mode");
        CHECK(r.reason == "invalid_field");
    }
    {
        const auto r = tasks::validate_task_entry(nlohmann::json {
            { "type", "Recruit" },
            { "params", { { "select", { 4 } }, { "confirm", { 4 } }, { "extra_tags_mode", 2 },
                            { "preserve_tags", { "支援机械" } } } } });
        CHECK(r.ok);
        CHECK(r.normalized.at("params").at("preserve_tags")
            == nlohmann::json::array({ "支援机械" }));
    }
    {
        const auto r = tasks::validate_task_entry(nlohmann::json {
            { "type", "Recruit" },
            { "params", { { "select", { 4 } }, { "confirm", { 4 } },
                            { "preserve_tags", { 1 } } } } });
        CHECK_FALSE(r.ok);
        CHECK(r.field == "params.preserve_tags");
        CHECK(r.reason == "invalid_type");
    }
    {
        const auto r = tasks::validate_task_entry(nlohmann::json {
            { "type", "Roguelike" }, { "params", { { "mode", 3 } } } });
        CHECK_FALSE(r.ok);
        CHECK(r.field == "params.mode");
        CHECK(r.reason == "invalid_field");
    }
    {
        const auto r = tasks::validate_task_entry(nlohmann::json {
            { "type", "Roguelike" },
            { "params",
                { { "mode", 1 }, { "investment_with_more_score", true }, { "investments_count", 999 },
                    { "stop_when_investment_full", true },
                    { "core_char_list", { { { "name", "清流" }, { "use_support", false } } } },
                    { "blackflow_start_rewards", 4095 },
                    { "preserve_unknown", { { "k", "v" } } } } } });
        CHECK(r.ok);
        CHECK(r.normalized.at("params").at("mode") == 1);
        CHECK(r.normalized.at("params").at("core_char_list").size() == 1);
        CHECK(r.normalized.at("params").at("preserve_unknown").at("k") == "v");
    }
    {
        const auto r = tasks::validate_task_entry(nlohmann::json {
            { "type", "Roguelike" }, { "params", { { "blackflow_start_rewards", 4096 } } } });
        CHECK_FALSE(r.ok);
        CHECK(r.field == "params.blackflow_start_rewards");
        CHECK(r.reason == "invalid_range");
    }
    {
        const auto r = tasks::validate_task_entry(nlohmann::json {
            { "type", "Recruit" }, { "params", nlohmann::json::object() } });
        CHECK_FALSE(r.ok);
        CHECK(r.field == "params.select");
        CHECK(r.reason == "missing_field");
    }
    {
        const auto r = tasks::validate_task_entry(nlohmann::json {
            { "type", "Infrast" }, { "params", nlohmann::json::object() } });
        CHECK_FALSE(r.ok);
        CHECK(r.field == "params.facility");
        CHECK(r.reason == "missing_field");
    }
    {
        const nlohmann::json params = {
            { "times", 2 },
            { "drops", { { "30011", 3 } } },
            { "custom_future_key", { { "nested", true } } },
        };
        const auto r = tasks::validate_task_entry(nlohmann::json {
            { "type", "Fight" }, { "params", params } });
        REQUIRE(r.ok);
        CHECK(r.normalized.at("params") == params);
        // 未列字段保留，未提供的已知字段不补默认值
        CHECK_FALSE(r.normalized.at("params").contains("stage"));
    }
    {
        const auto r = tasks::validate_task_entry(nlohmann::json {
            { "type", "Infrast" }, { "params", { { "facility", { "Manufacture", "Trade" } } } } });
        REQUIRE(r.ok);
        CHECK(r.normalized.at("params").at("facility").size() == 2);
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
    tasks::apply_derived_task_params("StartUp", injected_startup, "YoStarEN");
    CHECK(injected_startup.at("client_type") == "YoStarEN");
    CHECK(injected_startup.at("account_name") == "x");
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
        CHECK(r.normalized.at(2).at("params").at("stage") == "CE-6");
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
    REQUIRE(store.apply(doc).ok);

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

    const auto disk = nlohmann::json::parse(
        [&] {
            std::ifstream in { file, std::ios::binary };
            return std::string { std::istreambuf_iterator<char> { in },
                std::istreambuf_iterator<char> { } };
        }());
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
    {
        std::ofstream out { blocker, std::ios::binary };
        out << "x";
    }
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
    auto same_renamed = b;
    same_renamed[1]["name"] = "1-7";
    CHECK(tasks::same_queue_structure(renamed, same_renamed));

    auto shorter = b;
    shorter.erase(1);
    CHECK_FALSE(tasks::same_queue_structure(a, shorter));
    CHECK_FALSE(tasks::same_queue_structure(a, nlohmann::json::object()));
}

TEST_CASE("normalized_current_queue：兼容旧配置，区分队列损坏和条目错误")
{
    nlohmann::json queue;
    nlohmann::json doc = { { "task_queue", nullptr } };
    REQUIRE_FALSE(tasks::normalized_current_queue(doc, queue));
    CHECK(queue == nlohmann::json::array());

    doc["task_queue"] = "bad";
    auto error = tasks::normalized_current_queue(doc, queue);
    REQUIRE(error);
    CHECK(error->kind == tasks::QueueControlError::Kind::InvalidQueue);

    doc["task_queue"] = nlohmann::json::array({ { { "type", "Award" } }, { { "type", "Bad" } } });
    error = tasks::normalized_current_queue(doc, queue);
    REQUIRE(error);
    CHECK(error->kind == tasks::QueueControlError::Kind::InvalidEntry);
    CHECK(error->index == 1);
    CHECK(error->field == "type");
    CHECK(error->reason == "unknown_type");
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
            return id != 23 && !(reject_rollback && id == 21 && params.at("stage") == "CE-6");
        }
    };
    TempDir tmp;
    const auto file = tmp.path / "maaweb.json";
    cfg::ConfigStore store { file };
    REQUIRE(store.load_and_init().ok);
    auto before = store.document();
    before["game"]["client_type"] = "YoStarEN";
    auto& queue = before["task_queue"];
    queue = json(5, { { "type", "Fight" }, { "params", { { "stage", "LS-6" } } } });
    queue[2]["params"]["stage"] = "CE-6";
    REQUIRE(store.apply(before).ok);

    std::unique_ptr<core::MaaCoreAdapter> adapter = std::make_unique<ParamStub>(core::CoreCallbacks { });
    auto& stub = static_cast<ParamStub&>(*adapter);
    std::mutex mutex;
    tasks::TaskRunTracker tracker;
    tracker.register_active_tasks({ { 0, "Fight", 11 }, { 1, "Fight", 17, "running" },
        { 2, "Fight", 21 }, { 3, "Fight", 23 }, { 4, "Fight", 25 } });
    tasks::StartCoordinator coordinator(store, adapter, tracker, mutex);
    const std::function<void()> shutdown;
    const maaweb::webui::app::DaemonContext ctx { mutex, store, adapter, tracker, coordinator, shutdown };
    http::HttpServerConfig api;
    http::bind_tasks_api(api, ctx);
    http::bind_config_api(api, ctx, { });

    auto incoming = before;
    auto& next = incoming["task_queue"];
    next[1]["params"] = next[2]["params"] = { { "stage", "1-7" }, { "times", 2 } };
    const json first_old = { { "stage", "LS-6" }, { "client_type", "YoStarEN" }, { "server", "US" } };
    auto second_old = first_old;
    second_old["stage"] = "CE-6";
    const json new_params = { { "stage", "1-7" }, { "times", 2 },
        { "client_type", "YoStarEN" }, { "server", "US" } };

    const auto check_unchanged = [&] {
        CHECK(store.document() == before);
        CHECK(json::parse(std::ifstream(file)) == before);
    };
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
