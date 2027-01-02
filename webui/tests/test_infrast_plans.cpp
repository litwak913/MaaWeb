// 基建方案目录、导入与任务参数联动契约测试（023 P1）。
#include "core/core_native.h"
#include "core/core_paths.h"
#include "http/http_api.h"
#include "http/http_server.h"
#include "resources/infrast_plan_store.h"
#include "resources/item_catalog.h"
#include "resources/operator_catalog.h"
#include "resources/recruit_tag_catalog.h"
#include "resources/stage_catalog.h"
#include "tasks/infrast.h"
#include "test_util.h"
#include "util/path_encoding.h"

#include <doctest/doctest.h>
#include <nlohmann/json.hpp>

#include <array>
#include <barrier>
#include <filesystem>
#include <future>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace {

namespace fs = std::filesystem;
namespace core = maaweb::webui::core;
namespace resources = maaweb::webui::resources;
namespace tasks = maaweb::webui::tasks;

using maaweb::test::TempDir;
using maaweb::test::write_text;
using Json = nlohmann::json;

// 两份计划：首份带 H:mm 时间段与全部文本字段，次份只保留 period: null。
constexpr std::string_view kPlan = R"({
    "title": "测试方案",
    "description": "说明",
    "author": "keep-me",
    "plans": [
        { "name": "A", "description": "d1", "description_post": "p1",
          "period": [["8:00", "12:00"]], "rooms": {} },
        { "period": null }
    ]
})";

std::string plan_json(const std::string& title, int plans)
{
    Json doc = { { "title", title },
        { "description", "说明" },
        { "author", "keep" },
        { "plans", Json::array() } };
    for (int i = 0; i < plans; ++i) {
        doc["plans"].push_back({ { "name", "P" + std::to_string(i) }, { "rooms", Json::object() } });
    }
    return doc.dump();
}

struct Fixture {
    TempDir dir;
    fs::path resource_dir;
    fs::path data_dir;
    resources::InfrastPlanStore store;

    Fixture()
        : resource_dir(dir.path / "resource")
        , data_dir(dir.path / "data")
        , store(resource_dir, data_dir)
    {
    }

    fs::path builtin(const char* name) const { return resource_dir / "custom_infrast" / name; }
    fs::path imported(const std::string& name) const { return data_dir / "infrast" / name; }

    tasks::InfrastPlanResolver resolver() const
    {
        return [this](std::string_view filename, std::string& code)
                   -> std::optional<tasks::InfrastPlanTarget> {
            auto resolved = store.resolve(filename);
            if (!resolved.ok()) {
                code = resolved.error;
                return std::nullopt;
            }
            return std::move(resolved.target);
        };
    }
};

const Json* find_plan(const Json& snapshot, const std::string& id)
{
    for (const auto& item : snapshot.at("plans")) {
        if (item.at("id") == id) {
            return &item;
        }
    }
    return nullptr;
}

} // namespace

TEST_CASE("基建方案解析：结构、时间段归一、上限与字段定位")
{
    resources::InfrastPlanError error;
    const auto doc = resources::parse_infrast_plan(kPlan, error);
    REQUIRE(doc.has_value());
    CHECK(doc->title == "测试方案");
    CHECK(doc->description == "说明");
    REQUIRE(doc->plans.size() == 2);
    CHECK(doc->plans[0].index == 0);
    CHECK(doc->plans[0].name == "A");
    CHECK(doc->plans[0].description == "d1");
    CHECK(doc->plans[0].description_post == "p1");
    REQUIRE(doc->plans[0].period.size() == 1);
    CHECK(doc->plans[0].period[0].start == "08:00"); // H:mm 归一为 HH:mm
    CHECK(doc->plans[0].period[0].end == "12:00");
    CHECK(doc->plans[1].index == 1);
    CHECK_FALSE(doc->plans[1].name.has_value());
    CHECK_FALSE(doc->plans[1].description.has_value());
    CHECK(doc->plans[1].period.empty());
    // 未知字段原样保留，供详情回显与落盘。
    CHECK(doc->document.at("author") == "keep-me");
    CHECK(doc->document.at("plans").at(0).at("rooms").is_object());

    std::string normalized;
    CHECK(resources::valid_hhmm("0:00", normalized));
    CHECK(normalized == "00:00");
    CHECK(resources::valid_hhmm("23:59", normalized));
    CHECK(normalized == "23:59");
    for (const auto* text : { "", ":00", "24:00", "08:60", "0800", "8:0", "08:000", "aa:bb", "-1:00" }) {
        CAPTURE(text);
        CHECK_FALSE(resources::valid_hhmm(text, normalized));
    }

    const auto reject = [&](const std::string& text, const char* field, const char* reason) {
        CAPTURE(text);
        resources::InfrastPlanError failure;
        CHECK_FALSE(resources::parse_infrast_plan(text, failure).has_value());
        CHECK(failure.code == "invalid_infrast_plan");
        CHECK(failure.field == field);
        CHECK(failure.reason == reason);
    };
    reject("bad", "", "invalid_json");
    reject(std::string(kPlan) + char(0) + "extra", "", "invalid_json");
    reject("[]", "", "expected_object");
    reject(std::string(80, '[') + std::string(80, ']'), "", "too_deep");
    reject(R"({"plans":[]})", "/plans", "invalid_field");
    reject(R"({"plans":{}})", "/plans", "invalid_field");
    reject(R"({"plans":[1]})", "/plans/0", "invalid_field");
    reject(R"({"title":1,"plans":[{}]})", "/title", "invalid_field");
    reject(R"({"description":[],"plans":[{}]})", "/description", "invalid_field");
    reject(R"({"plans":[{"name":1}]})", "/plans/0/name", "invalid_field");
    reject(R"({"plans":[{"description_post":1}]})", "/plans/0/description_post", "invalid_field");
    reject(R"({"plans":[{"period":"08:00"}]})", "/plans/0/period", "invalid_field");
    reject(R"({"plans":[{"period":[["08:00"]]}]})", "/plans/0/period/0", "invalid_field");
    reject(R"({"plans":[{"period":[["08:00","12:00","20:00"]]}]})", "/plans/0/period/0", "invalid_field");
    reject(R"({"plans":[{"period":[["24:00","12:00"]]}]})", "/plans/0/period/0", "invalid_field");
    reject(R"({"plans":[{"period":[["08:00","12:60"]]}]})", "/plans/0/period/0", "invalid_field");
    reject(R"({"plans":[{"period":[["10:00","9:59"]]}]})", "/plans/0/period/0", "invalid_field");
    reject(R"({"plans":[{"period":[[8,"12:00"]]}]})", "/plans/0/period/0", "invalid_field");
    reject(R"({"plans":[{"period":[["08:00","12:00"],[]]}]})", "/plans/0/period/1", "invalid_field");

    // 上限：标题、文本、计划数量、每计划时间段数量与文件大小。
    reject(Json { { "title", std::string(resources::kInfrastPlanMaxTitleBytes + 1, 'a') },
               { "plans", Json::array({ Json::object() }) } }
               .dump(),
        "/title", "invalid_field");
    reject(Json { { "plans", Json::array({ { { "name", std::string(resources::kInfrastPlanMaxTextBytes + 1, 'a') } } }) } }
               .dump(),
        "/plans/0/name", "invalid_field");
    Json many_plans = { { "plans", Json::array() } };
    for (std::size_t i = 0; i <= resources::kInfrastPlanMaxPlans; ++i) {
        many_plans["plans"].push_back(Json::object());
    }
    reject(many_plans.dump(), "/plans", "invalid_field");
    Json many_periods = { { "plans", Json::array({ { { "period", Json::array() } } }) } };
    for (std::size_t i = 0; i <= resources::kInfrastPlanMaxPeriods; ++i) {
        many_periods["plans"][0]["period"].push_back(Json::array({ "08:00", "12:00" }));
    }
    reject(many_periods.dump(), "/plans/0/period", "invalid_field");

    resources::InfrastPlanError too_large;
    CHECK_FALSE(resources::parse_infrast_plan(
        std::string(resources::kInfrastPlanMaxBytes + 1, ' '), too_large)
            .has_value());
    CHECK(too_large.code == "infrast_plan_too_large");
}

TEST_CASE("基建方案目录：内置与导入枚举、跳过坏文件、顺序与可用性降级")
{
    Fixture fx;
    write_text(fx.builtin("153_layout_3_times_a_day.json"), plan_json("153 一天三换", 3));
    write_text(fx.builtin("243_layout_4_times_a_day.json"), plan_json("243 一天四换", 4));
    write_text(fx.builtin("bad.json"), "{ broken");
    write_text(fx.builtin("note.txt"), "{}");
    write_text(fx.builtin(".hidden.json"), "{}");
    write_text(fx.builtin("old/legacy.json"), plan_json("旧方案", 1)); // 子目录不进列表
    fs::create_directories(fx.builtin("dir.json")); // 目录不是方案
#ifndef _WIN32
    write_text(fx.dir.path / "outside.json", plan_json("外部", 1));
    fs::create_symlink(fx.dir.path / "outside.json", fx.builtin("link.json"));
#endif
    const auto imported = fx.store.import_plan("mine.json", plan_json("导入方案", 2));
    REQUIRE(imported.ok());

    const Json snapshot = fx.store.snapshot();
    CHECK(snapshot.at("available") == true);
    CHECK(snapshot.at("resource_dir") == true);
    const auto& plans = snapshot.at("plans");
    REQUIRE(plans.size() == 3);
    // 内置按文件名升序在前，导入在后。
    CHECK(plans.at(0).at("id") == "builtin/153_layout_3_times_a_day.json");
    CHECK(plans.at(1).at("id") == "builtin/243_layout_4_times_a_day.json");
    CHECK(plans.at(2).at("id") == imported.summary.at("id"));

    const Json& preset = plans.at(0);
    CHECK(preset.at("source") == "builtin");
    CHECK(preset.at("filename") == "153_layout_3_times_a_day.json");
    CHECK(preset.at("label_key") == "Infrast.Preset.153Time3");
    CHECK(preset.at("title") == "153 一天三换");
    CHECK(preset.at("name") == "153 一天三换");
    CHECK(preset.at("description") == "说明");
    CHECK(preset.at("plan_count") == 3);
    REQUIRE(preset.at("plans").size() == 3);
    CHECK(preset.at("plans").at(2).at("index") == 2);
    CHECK(preset.at("plans").at(0).at("period") == Json::array());

    const Json& mine = plans.at(2);
    CHECK(mine.at("source") == "imported");
    CHECK(mine.at("label_key").is_null());
    CHECK(mine.at("plan_count") == 2);

    // 内置目录缺失：仍返回 200 与已导入条目。
    fs::remove_all(fx.resource_dir / "custom_infrast");
    const Json builtin_gone = fx.store.snapshot();
    CHECK(builtin_gone.at("resource_dir") == false);
    CHECK(builtin_gone.at("available") == true);
    CHECK(builtin_gone.at("plans").size() == 1);

    // 两个目录都不可用：available=false、空列表，不产生 5xx。
    fs::remove_all(fx.data_dir / "infrast");
    const Json empty = fx.store.snapshot();
    CHECK(empty.at("available") == false);
    CHECK(empty.at("resource_dir") == false);
    CHECK(empty.at("plans").empty());

    resources::InfrastPlanStore none({ }, { });
    const Json nothing = none.snapshot();
    CHECK(nothing.at("available") == false);
    CHECK(nothing.at("resource_dir") == false);
    CHECK(nothing.at("plans").empty());
}

TEST_CASE("基建方案导入：文件名规则、稳定错误码、原子落盘与回读")
{
    Fixture fx;
    for (const auto* name : { "", ".json", "../x.json", "C:\\x.json", "/x.json", "a/b.json", "x.txt",
             "a\nb.json" }) {
        CAPTURE(name);
        CHECK(fx.store.import_plan(name, kPlan).error == "invalid_infrast_filename");
    }

    const auto reject = [&](const std::string& text, const char* field, const char* reason) {
        CAPTURE(text);
        const auto result = fx.store.import_plan("a.json", text);
        CHECK(result.error == "invalid_infrast_plan");
        CHECK(result.field == field);
        CHECK(result.reason == reason);
    };
    reject("bad", "", "invalid_json");
    reject(R"({"plans":[]})", "/plans", "invalid_field");
    reject(R"({"plans":[{},{"period":[["23:00","1:00"]]}]})", "/plans/1/period/0", "invalid_field");
    reject(R"({"plans":[{"period":[["24:00","12:00"]]}]})", "/plans/0/period/0", "invalid_field");
    CHECK_FALSE(fs::exists(fx.data_dir / "infrast"));

    const auto first = fx.store.import_plan("方案.json", kPlan);
    REQUIRE(first.ok());
    const auto first_id = first.summary.at("id").get<std::string>();
    REQUIRE(first_id.starts_with("imported/"));
    std::string code;
    const auto target = fx.resolver()(first_id, code);
    REQUIRE(target);
    REQUIRE(target->plans.size() == 2);
    CHECK(target->plans[0].name == "A");
    REQUIRE(target->plans[0].period.size() == 1);
    CHECK(target->plans[0].period[0].start == "08:00");
    CHECK(target->plans[0].period[0].end == "12:00");
    CHECK(target->plans[1].period.empty());
    const auto name = first_id.substr(9);
    CHECK(name.size() == 37);
    CHECK(name.ends_with(".json"));
    CHECK(name.substr(0, 32).find_first_not_of("0123456789abcdef") == std::string::npos);
    CHECK(first.summary.at("filename") == "方案.json");
    CHECK(first.summary.at("source") == "imported");
    CHECK(first.summary.at("title") == "测试方案");
    CHECK(first.summary.at("plan_count") == 2);
    CHECK(first.summary.at("plans").at(0).at("period") == Json::parse(R"([["08:00","12:00"]])"));
    CHECK(first.summary.at("plans").at(1).at("index") == 1);
    CHECK(first.summary.at("plans").at(1).at("name").is_null());
    // 落盘内容即校验通过的文档（core 与校验器读同一份字节）。
    CHECK(Json::parse(maaweb::test::read_text(fx.imported(name))) == Json::parse(kPlan));

    // 详情回读：标题、计划数量、时间段与计划索引一致。
    const auto detail = fx.store.detail(first_id);
    REQUIRE(detail.has_value());
    CHECK(detail->at("source") == "imported");
    CHECK(detail->at("filename") == "方案.json");
    CHECK(detail->at("document") == Json::parse(kPlan));

    // 列表回读同样保留原始上传名，落盘文件仍使用 daemon 生成的物理名。
    const Json snapshot = fx.store.snapshot();
    const auto* listed = find_plan(snapshot, first_id);
    REQUIRE(listed != nullptr);
    CHECK(listed->at("filename") == "方案.json");

    // 独立 ID，不覆盖既有文件。
    const auto second = fx.store.import_plan("方案.json", plan_json("另一份", 1));
    REQUIRE(second.ok());
    CHECK(second.summary.at("id") != first.summary.at("id"));
    std::size_t plan_files = 0;
    for (const auto& entry : fs::directory_iterator(fx.data_dir / "infrast")) {
        if (entry.is_regular_file()) {
            ++plan_files;
        }
    }
    CHECK(plan_files == 2);

    SUBCASE("展示元数据缺失时回退生成文件名")
    {
        fs::remove(fx.data_dir / "infrast" / ".meta" / (name.substr(0, 32) + ".json"));
        const Json fallback_snapshot = fx.store.snapshot();
        const auto* fallback_list = find_plan(fallback_snapshot, first_id);
        REQUIRE(fallback_list != nullptr);
        CHECK(fallback_list->at("filename") == name);
        const auto fallback_detail = fx.store.detail(first_id);
        REQUIRE(fallback_detail.has_value());
        CHECK(fallback_detail->at("filename") == name);
    }

    SUBCASE("超限内容")
    {
        std::string content { kPlan };
        content.resize(resources::kInfrastPlanMaxBytes + 1, ' ');
        CHECK(fx.store.import_plan("a.json", content).error == "infrast_plan_too_large");
    }
    SUBCASE("导入目录被文件占用")
    {
        fs::remove_all(fx.data_dir / "infrast");
        write_text(fx.data_dir / "infrast", "blocked");
        CHECK(fx.store.import_plan("a.json", kPlan).error == "infrast_plan_write_failed");
    }
#ifndef _WIN32
    SUBCASE("导入目录是符号链接")
    {
        fs::remove_all(fx.data_dir / "infrast");
        write_text(fx.dir.path / "external" / "x.json", kPlan);
        fs::create_directory_symlink(fx.dir.path / "external", fx.data_dir / "infrast");
        CHECK(fx.store.import_plan("a.json", kPlan).error == "infrast_plan_write_failed");
    }
#endif
}

TEST_CASE("基建方案解析：逻辑 ID、旧绝对路径迁移与越界拒绝")
{
    Fixture fx;
    write_text(fx.builtin("a.json"), plan_json("内置", 2));
    write_text(fx.builtin("bad.json"), "{");
    write_text(fx.builtin("big.json"), std::string(resources::kInfrastPlanMaxBytes + 1, ' '));
    fs::create_directories(fx.builtin("sub.json"));
#ifndef _WIN32
    write_text(fx.dir.path / "outside.json", plan_json("外部", 1));
    fs::create_symlink(fx.dir.path / "outside.json", fx.builtin("link.json"));
#endif
    const auto imported = fx.store.import_plan("a.json", plan_json("导入", 3));
    REQUIRE(imported.ok());
    const auto imported_name = imported.summary.at("id").get<std::string>().substr(9);

    const auto resolved = fx.store.resolve("builtin/a.json");
    REQUIRE(resolved.ok());
    CHECK(resolved.target.id == "builtin/a.json");
    CHECK(resolved.target.plan_count == 2);
    CHECK(fs::path(resolved.target.path).is_absolute());
    CHECK(fs::path(resolved.target.path) == fx.builtin("a.json"));

    // 旧配置里的绝对路径：受控目录内迁移为逻辑 ID。
    const auto legacy_builtin = fx.store.resolve(maaweb::webui::util::path_to_utf8(fx.builtin("a.json")));
    REQUIRE(legacy_builtin.ok());
    CHECK(legacy_builtin.target.id == "builtin/a.json");
    CHECK(legacy_builtin.target.path == resolved.target.path);
    const auto legacy_imported
        = fx.store.resolve(maaweb::webui::util::path_to_utf8(fx.imported(imported_name)));
    REQUIRE(legacy_imported.ok());
    CHECK(legacy_imported.target.id == imported.summary.at("id").get<std::string>());
    CHECK(legacy_imported.target.plan_count == 3);

    // 越界、语法非法、缺失与损坏一律拒绝。
    CHECK(fx.store.resolve(maaweb::webui::util::path_to_utf8(fx.dir.path / "outside.json")).error
        == "infrast_plan_out_of_scope");
    CHECK(fx.store.resolve("a.json").error == "infrast_plan_out_of_scope");
    CHECK(fx.store.resolve("builtin/../a.json").error == "infrast_plan_out_of_scope");
    CHECK(fx.store.resolve("builtin/a.txt").error == "infrast_plan_out_of_scope");
    CHECK(fx.store.resolve("other/a.json").error == "infrast_plan_out_of_scope");
    CHECK(fx.store.resolve("imported/../a.json").error == "infrast_plan_out_of_scope");
    CHECK(fx.store.resolve("builtin/missing.json").error == "infrast_plan_not_found");
    CHECK(fx.store.resolve("builtin/sub.json").error == "infrast_plan_not_found");
    CHECK(fx.store.resolve("imported/" + std::string(32, 'a') + ".json").error
        == "infrast_plan_not_found");
    CHECK(fx.store.resolve("builtin/bad.json").error == "invalid_infrast_plan");
    CHECK(fx.store.resolve("builtin/big.json").error == "invalid_infrast_plan");
#ifndef _WIN32
    CHECK(fx.store.resolve("builtin/link.json").error == "infrast_plan_not_found");
#endif

    // 详情只接受接口返回的逻辑 ID。
    CHECK(fx.store.detail("builtin/a.json").has_value());
    CHECK_FALSE(fx.store.detail("builtin/missing.json").has_value());
    CHECK_FALSE(fx.store.detail("bad.json").has_value());
    CHECK_FALSE(fx.store.detail(maaweb::webui::util::path_to_utf8(fx.builtin("a.json"))).has_value());
}

TEST_CASE("基建方案任务参数联动：写入规范化、越界校验与下发展开")
{
    Fixture fx;
    write_text(fx.builtin("a.json"), plan_json("内置", 2));
    const auto resolver = fx.resolver();
    const auto legacy = maaweb::webui::util::path_to_utf8(fx.builtin("a.json"));

    SUBCASE("写入前：逻辑 ID 与受控目录内旧绝对路径都规范化为逻辑 ID")
    {
        Json params = { { "mode", tasks::kInfrastModeCustom }, { "filename", "builtin/a.json" },
            { "plan_index", 1 } };
        CHECK_FALSE(tasks::normalize_infrast_params(params, resolver).has_value());
        CHECK(params.at("filename") == "builtin/a.json");
        CHECK(params.at("plan_index") == 1);

        Json migrated = { { "mode", tasks::kInfrastModeCustom }, { "filename", legacy } };
        CHECK_FALSE(tasks::normalize_infrast_params(migrated, resolver).has_value());
        CHECK(migrated.at("filename") == "builtin/a.json");
    }
    SUBCASE("非自定义模式不校验，参数原样保留")
    {
        for (const auto mode : { 0, 20000 }) {
            Json params = { { "mode", mode }, { "filename", "/etc/passwd" }, { "plan_index", -1 } };
            CHECK_FALSE(tasks::normalize_infrast_params(params, resolver).has_value());
            CHECK(params.at("filename") == "/etc/passwd");
            CHECK(params.at("plan_index") == -1);
        }
    }
    SUBCASE("自定义模式缺 filename 或 plan_index 越界")
    {
        Json missing = { { "mode", tasks::kInfrastModeCustom } };
        auto failure = tasks::normalize_infrast_params(missing, resolver);
        REQUIRE(failure.has_value());
        CHECK(failure->field == "params.filename");
        CHECK(failure->reason == "missing_field");

        Json blank = { { "mode", tasks::kInfrastModeCustom }, { "filename", "" } };
        failure = tasks::normalize_infrast_params(blank, resolver);
        REQUIRE(failure.has_value());
        CHECK(failure->reason == "missing_field");

        for (const auto index : { -1, 2, 99 }) {
            Json params = { { "mode", tasks::kInfrastModeCustom },
                { "filename", "builtin/a.json" }, { "plan_index", index } };
            failure = tasks::normalize_infrast_params(params, resolver);
            REQUIRE(failure.has_value());
            CHECK(failure->field == "params.plan_index");
            CHECK(failure->reason == "infrast_plan_index_out_of_range");
        }
    }
    SUBCASE("越权路径与缺失文件返回稳定 reason")
    {
        Json outside = { { "mode", tasks::kInfrastModeCustom }, { "filename", "/etc/passwd" } };
        auto failure = tasks::normalize_infrast_params(outside, resolver);
        REQUIRE(failure.has_value());
        CHECK(failure->field == "params.filename");
        CHECK(failure->reason == "infrast_plan_out_of_scope");

        Json gone = { { "mode", tasks::kInfrastModeCustom },
            { "filename", "builtin/missing.json" } };
        failure = tasks::normalize_infrast_params(gone, resolver);
        REQUIRE(failure.has_value());
        CHECK(failure->reason == "infrast_plan_not_found");

        // 未注入 resolver 时拒绝下发，绝不把逻辑 ID 交给 core。
        Json params = { { "mode", tasks::kInfrastModeCustom }, { "filename", "builtin/a.json" } };
        failure = tasks::normalize_infrast_params(params, { });
        REQUIRE(failure.has_value());
        CHECK(failure->reason == "infrast_plan_not_found");
    }
    SUBCASE("下发前展开为绝对路径并复核")
    {
        Json params = { { "mode", tasks::kInfrastModeCustom }, { "filename", "builtin/a.json" },
            { "plan_index", 0 } };
        CHECK_FALSE(tasks::expand_infrast_params(params, resolver).has_value());
        CHECK(params.at("filename") == legacy);
        CHECK(params.at("plan_index") == 0);

        fs::remove(fx.builtin("a.json"));
        Json stale = { { "mode", tasks::kInfrastModeCustom }, { "filename", "builtin/a.json" } };
        const auto failure = tasks::expand_infrast_params(stale, resolver);
        REQUIRE(failure.has_value());
        CHECK(failure->reason == "infrast_plan_not_found");
        CHECK(stale.at("filename") == "builtin/a.json"); // 失败不改写参数
    }
    SUBCASE("队列级校验返回原下标")
    {
        Json queue = Json::array({
            { { "type", "Infrast" }, { "params", { { "mode", 0 } } } },
            { { "type", "Infrast" },
                { "params", { { "mode", tasks::kInfrastModeCustom }, { "filename", "builtin/a.json" }, { "plan_index", 5 } } } },
        });
        const auto failure = tasks::normalize_infrast_queue(queue, resolver);
        REQUIRE(failure.has_value());
        CHECK(failure->index == 1);
        CHECK(failure->failure.field == "params.plan_index");
        CHECK(failure->failure.reason == "infrast_plan_index_out_of_range");
    }
}

TEST_CASE("基建方案并发导入保留各自原始文件名")
{
    Fixture fx;
    write_text(fx.builtin("a.json"), plan_json("内置", 2));
    constexpr int kCount = 8;
    std::array<std::future<resources::InfrastPlanImport>, kCount> writers;
    for (int i = 0; i < kCount; ++i) {
        writers[i] = std::async(std::launch::async, [&, i] {
            return fx.store.import_plan("并发" + std::to_string(i) + ".json",
                plan_json("方案" + std::to_string(i), 1));
        });
    }
    std::array<std::string, kCount> ids;
    std::array<std::string, kCount> originals;
    for (int i = 0; i < kCount; ++i) {
        const auto result = writers[i].get();
        REQUIRE(result.ok());
        ids[i] = result.summary.at("id").get<std::string>();
        originals[i] = result.summary.at("filename").get<std::string>();
        CHECK(originals[i] == "并发" + std::to_string(i) + ".json");
    }
    const auto snapshot = fx.store.snapshot();
    for (int i = 0; i < kCount; ++i) {
        const auto* item = find_plan(snapshot, ids[i]);
        REQUIRE(item != nullptr);
        CHECK(item->at("filename") == originals[i]);
        const auto detail = fx.store.detail(ids[i]);
        REQUIRE(detail.has_value());
        CHECK(detail->at("filename") == originals[i]);
    }
}

TEST_CASE("基建方案目录并发读取返回一致快照")
{
    Fixture fx;
    write_text(fx.builtin("a.json"), plan_json("内置", 2));
    write_text(fx.builtin("b.json"), plan_json("内置二", 1));
    REQUIRE(fx.store.import_plan("mine.json", kPlan).ok());
    const auto resolver = fx.resolver();

    const auto expected = fx.store.snapshot();
    std::array<std::future<bool>, 8> readers;
    std::barrier start(readers.size());
    for (auto& reader : readers) {
        reader = std::async(std::launch::async, [&] {
            start.arrive_and_wait();
            const auto snapshot = fx.store.snapshot();
            Json params = { { "mode", tasks::kInfrastModeCustom },
                { "filename", "builtin/a.json" } };
            return snapshot == expected
                && tasks::expand_infrast_params(params, resolver).has_value() == false
                && params.at("filename") == maaweb::webui::util::path_to_utf8(fx.builtin("a.json"));
        });
    }
    for (auto& reader : readers) {
        CHECK(reader.get());
    }
}

TEST_CASE("HTTP：基建方案列表、详情与导入经 bind_resources_api 返回契约字段与稳定错误码")
{
    Fixture fx;
    write_text(fx.builtin("a.json"), plan_json("内置", 2));
    maaweb::webui::resources::RecruitTagCatalog tags(fx.resource_dir, [] { return std::string("Official"); });
    maaweb::webui::resources::OperatorCatalog operators(fx.resource_dir, [] { return std::string("Official"); });
    maaweb::webui::resources::ItemCatalog items(fx.resource_dir, [] { return std::string("Official"); });
    maaweb::webui::resources::StageCatalog stages(fx.resource_dir, [] { return std::string("Official"); });

    maaweb::webui::http::HttpServerConfig config;
    maaweb::webui::http::bind_resources_api(config, tags, operators, items, stages, fx.store);

    const auto list = config.get_resource_infrast_plans();
    REQUIRE(list.status == 200);
    const Json body = Json::parse(list.body);
    CHECK(body.at("available") == true);
    CHECK(body.at("resource_dir") == true);
    REQUIRE(body.at("plans").size() == 1);
    CHECK(body.at("plans").at(0).at("id") == "builtin/a.json");

    const auto detail = config.get_resource_infrast_plan("builtin/a.json");
    REQUIRE(detail.status == 200);
    CHECK(Json::parse(detail.body).at("document").at("title") == "内置");
    for (const auto* id : { "builtin/missing.json", "bad.json", "../etc/passwd", "" }) {
        CAPTURE(id);
        const auto missing = config.get_resource_infrast_plan(id);
        CHECK(missing.status == 404);
        CHECK(Json::parse(missing.body).at("error") == "not_found");
    }

    const auto created = config.post_resource_infrast_plan(
        Json { { "filename", "方案.json" }, { "content", kPlan } }.dump());
    REQUIRE(created.status == 201);
    const Json summary = Json::parse(created.body);
    CHECK(summary.at("source") == "imported");
    CHECK(summary.at("filename") == "方案.json");
    CHECK(summary.at("plan_count") == 2);
    const Json listed_after_import = Json::parse(config.get_resource_infrast_plans().body);
    REQUIRE(listed_after_import.at("plans").size() == 2);
    const auto* listed_imported
        = find_plan(listed_after_import, summary.at("id").get<std::string>());
    REQUIRE(listed_imported != nullptr);
    CHECK(listed_imported->at("filename") == "方案.json");

    const auto error_of = [&](const std::string& request) {
        return Json::parse(config.post_resource_infrast_plan(request).body).at("error");
    };
    CHECK(error_of("not json") == "invalid_json");
    CHECK(error_of(R"({"filename":"a.json"})") == "invalid_infrast_request");
    CHECK(error_of(R"({"filename":"a.json","content":"{}","extra":1})") == "invalid_infrast_request");
    CHECK(error_of(R"({"filename":1,"content":"{}"})") == "invalid_infrast_request");
    CHECK(error_of(Json { { "filename", "x.txt" }, { "content", kPlan } }.dump())
        == "invalid_infrast_filename");
    const auto invalid = config.post_resource_infrast_plan(
        Json { { "filename", "a.json" }, { "content", R"({"plans":[]})" } }.dump());
    CHECK(invalid.status == 400);
    CHECK(Json::parse(invalid.body)
        == Json { { "error", "invalid_infrast_plan" },
            { "params", { { "field", "/plans" }, { "reason", "invalid_field" } } } });
    const auto too_large = config.post_resource_infrast_plan(
        Json { { "filename", "a.json" },
            { "content", std::string(resources::kInfrastPlanMaxBytes + 1, ' ') } }
            .dump());
    CHECK(too_large.status == 413);
    CHECK(Json::parse(too_large.body).at("error") == "infrast_plan_too_large");
}

TEST_CASE("基建方案目录：真实 core 资源枚举与自定义基建追加" * doctest::test_suite("native"))
{
    const auto core_dir = maaweb::test::native_core_dir().value();
    // user_dir 先声明：Native 实例销毁后再清理 debug/ 与 cache/。
    const TempDir user_dir;
    resources::InfrastPlanStore store(core_dir / "resource", user_dir.path);

    const Json snapshot = store.snapshot();
    REQUIRE(snapshot.at("resource_dir") == true);
    REQUIRE(snapshot.at("available") == true);
    // WPF DefaultInfrastList 的五个内置预设；资源包新增文件同样出现在列表中。
    struct Preset {
        const char* id;
        int plans;
    };
    for (const auto& [id, plans] : {
             Preset { "builtin/153_layout_3_times_a_day.json", 3 },
             Preset { "builtin/153_layout_4_times_a_day.json", 4 },
             Preset { "builtin/243_layout_3_times_a_day.json", 3 },
             Preset { "builtin/243_layout_4_times_a_day.json", 4 },
             Preset { "builtin/333_layout_for_Orundum_3_times_a_day.json", 3 },
         }) {
        CAPTURE(id);
        const auto* item = find_plan(snapshot, id);
        REQUIRE(item != nullptr);
        CHECK(item->at("source") == "builtin");
        CHECK(item->at("plan_count") == plans);
        CHECK(item->at("label_key").is_string());
        CHECK(item->at("plans").size() == plans);
    }
    CHECK(snapshot.at("plans").size() >= 5);

    const auto resolved = store.resolve("builtin/153_layout_3_times_a_day.json");
    REQUIRE(resolved.ok());
    CHECK(resolved.target.plan_count == 3);
    CHECK(fs::path(resolved.target.path).is_absolute());

    const auto probe = core::probe_core_dir({ core_dir });
    REQUIRE_MESSAGE(probe.found, probe.detail);
    maaweb::test::Collector collector;
    core::CoreNative native(collector.callbacks());
    REQUIRE_MESSAGE(
        native.load(core::CorePaths { probe.lib_path, probe.dir, user_dir.path }).ok, "core 装载失败");

    // core 在 append 阶段即读取方案文件：绝对路径 + 合法 plan_index 受理，仅校验不启动任务。
    Json params = {
        { "mode", tasks::kInfrastModeCustom },
        { "facility", { "Mfg", "Trade", "Power" } },
        { "filename", resolved.target.path },
        { "plan_index", 0 },
    };
    const auto task_id = native.append_task("Infrast", params);
    REQUIRE(task_id > core::kInvalidTaskId);
    CHECK(native.set_task_params(task_id, params));
    REQUIRE(native.clear_tasks());

    // 越界 plan_index 由 core 兜底拒绝（daemon 侧同样会在写入与启动预检拦截）。
    params["plan_index"] = static_cast<int>(resolved.target.plan_count);
    CHECK(native.append_task("Infrast", params) == core::kInvalidTaskId);
    REQUIRE(native.clear_tasks());

    // 只给临时导入的副本设置时段，不改发布目录。旧下标越界仍应按时段选中第二班。
    Fixture fx;
    const auto detail = store.detail(resolved.target.id);
    REQUIRE(detail);
    auto document = detail->at("document");
    for (auto& plan : document.at("plans"))
        plan.erase("period");
    document["plans"][1]["period"] = Json::array({ Json::array({ "00:00", "23:59" }) });
    const auto imported = fx.store.import_plan("timed.json", document.dump());
    REQUIRE(imported.ok());
    params["filename"] = imported.summary.at("id");
    const Json entry = { { "params", params }, { "gui", { { "infrast", { { "plan_auto", true } } } } } };
    auto decision = tasks::resolve_infrast(entry, { });
    REQUIRE_FALSE(tasks::prepare_infrast_plan(entry, 1798853400000LL, fx.resolver(), decision));
    decision.apply(params);
    REQUIRE_FALSE(tasks::expand_infrast_params(params, fx.resolver()));
    CHECK(params.at("plan_index") == 1);
    const auto automatic = native.append_task("Infrast", params);
    REQUIRE(automatic > core::kInvalidTaskId);
    CHECK(native.set_task_params(automatic, params));
    REQUIRE(native.clear_tasks());
}
