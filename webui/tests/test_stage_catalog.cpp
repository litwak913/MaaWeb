#include "http/http_api.h"
#include "http/http_server.h"
#include "resources/item_catalog.h"
#include "resources/operator_catalog.h"
#include "resources/recruit_tag_catalog.h"
#include "resources/stage_catalog.h"
#include "test_util.h"

#include <doctest/doctest.h>
#include <httplib.h>

namespace {

using maaweb::test::TempDir;
using maaweb::test::write_text;
using maaweb::webui::resources::ItemCatalog;
using maaweb::webui::resources::lookup_ap_cost;
using maaweb::webui::resources::migrate_legacy_resource_stage;
using maaweb::webui::resources::OperatorCatalog;
using maaweb::webui::resources::parse_stages_json;
using maaweb::webui::resources::RecruitTagCatalog;
using maaweb::webui::resources::StageCatalog;
using maaweb::webui::resources::yj_day_of_week;
using Json = nlohmann::json;

constexpr std::int64_t kOfficialBeforeMonday = 1798401599999LL; // UTC 2026-12-27 19:59:59.999 → 鹰历周日
constexpr std::int64_t kOfficialMonday = 1798401600000LL; // UTC 2026-12-27 20:00:00 → 鹰历周一

Json find_stage(const Json& snapshot, const std::string& value)
{
    for (const auto& row : snapshot.at("stages")) {
        if (row.at("value") == value) {
            return row;
        }
    }
    FAIL("未找到关卡: " << value);
    return nullptr;
}

int free_loopback_port()
{
    for (int attempt = 0; attempt < 10; ++attempt) {
        httplib::Server probe;
        const int port = probe.bind_to_any_port("127.0.0.1");
        if (port > 0) {
            probe.stop();
            return port;
        }
    }
    return 0;
}

} // namespace

TEST_CASE("关卡纯函数：旧顶关代号迁移映射")
{
    CHECK(migrate_legacy_resource_stage("CE-6") == "CE");
    CHECK(migrate_legacy_resource_stage("LS-6") == "LS");
    CHECK(migrate_legacy_resource_stage("CA-5") == "CA");
    CHECK(migrate_legacy_resource_stage("AP-5") == "AP");
    CHECK(migrate_legacy_resource_stage("SK-5") == "SK");
    CHECK(migrate_legacy_resource_stage("CE-5") == "CE-5");
    CHECK(migrate_legacy_resource_stage("ce-6") == "ce-6");
    CHECK(migrate_legacy_resource_stage("12-17-HARD") == "12-17-HARD");
    CHECK(migrate_legacy_resource_stage("").empty());
}

TEST_CASE("关卡时区与鹰历 04:00 换日")
{
    CHECK(yj_day_of_week(kOfficialBeforeMonday, "Official") == 7);
    CHECK(yj_day_of_week(kOfficialMonday, "Official") == 1);
    // Bilibili 与 Official 共用 UTC+8
    CHECK(yj_day_of_week(kOfficialBeforeMonday, "Bilibili") == 7);
    CHECK(yj_day_of_week(kOfficialMonday, "txwy") == 1);
    // YoStarJP / YoStarKR 为 UTC+9：UTC 19:00 即本地次日 04:00
    CHECK(yj_day_of_week(1798397999999LL, "YoStarJP") == 7);
    CHECK(yj_day_of_week(1798398000000LL, "YoStarJP") == 1);
    CHECK(yj_day_of_week(1798398000000LL, "YoStarKR") == 1);
    // YoStarEN 为 UTC-7：UTC 11:00 才是本地 04:00
    CHECK(yj_day_of_week(1798369199000LL, "YoStarEN") == 6);
    CHECK(yj_day_of_week(1798369200000LL, "YoStarEN") == 7);
}

TEST_CASE("stages.json 纯解析与 WPF apCost 查询口径")
{
    const auto parsed = parse_stages_json(R"([
        {"code":"CE-5","stageId":"wk_melee_5","apCost":30},
        {"code":"CE-6","stageId":"wk_melee_6","apCost":36},
        {"code":"1-2","stageId":"main_01-02","apCost":0},
        {"code":"12-17","stageId":"main_12-15","apCost":21},
        {"code":"12-17","stageId":"tough_12-15","apCost":21},
        {"code":"NO-AP","stageId":"x_1"},
        {"code":"BAD-AP","stageId":"x_2","apCost":"abc"},
        {"code":""},
        "not-an-object"
    ])");
    REQUIRE(parsed.has_value());

    // API 补全用的 by_code 不合成无编号 CE，且区分 normal/tough。
    CHECK(!parsed->by_code.contains("CE"));
    REQUIRE(parsed->by_code.at("12-17").normal.has_value());
    REQUIRE(parsed->by_code.at("12-17").tough.has_value());
    CHECK(parsed->by_code.at("12-17").normal->stage_id == "main_12-15");
    CHECK(parsed->by_code.at("12-17").tough->stage_id == "tough_12-15");
    REQUIRE(parsed->by_code.at("NO-AP").normal.has_value());
    CHECK(!parsed->by_code.at("NO-AP").normal->ap_cost.has_value());

    // lookup_ap_cost 对齐 WPF：无编号前缀取系列最小下界（即使 CE-1 不存在）。
    CHECK(lookup_ap_cost(*parsed, "CE") == 30);
    CHECK(lookup_ap_cost(*parsed, "ce-6") == 36);
    CHECK(lookup_ap_cost(*parsed, "CE-5-Hard") == 30);
    CHECK(!lookup_ap_cost(*parsed, "1-2").has_value()); // apCost=0 不进 WPF 理智表
    CHECK(!lookup_ap_cost(*parsed, "NO-AP").has_value());
    CHECK(!lookup_ap_cost(*parsed, "unknown").has_value());
    CHECK(!lookup_ap_cost(*parsed, "").has_value());

    CHECK(!parse_stages_json("{}").has_value());
    CHECK(!parse_stages_json("{broken").has_value());
}

TEST_CASE("StageCatalog 本地快照：常驻骨架、元数据补全、开放状态与降级容错")
{
    TempDir tmp;
    const auto resource_dir = tmp.path / "resource";
    write_text(resource_dir / "stages.json", R"([
        {"code":"1-7","stageId":"main_01-07","apCost":6},
        {"code":"CE-6","stageId":"wk_melee_6","apCost":36},
        {"code":"12-17","stageId":"main_12-15","apCost":21},
        {"code":"12-17","stageId":"tough_12-15","apCost":21},
        {"code":"OF-F3","stageId":"a003_f03_perm","apCost":15}
    ])");
    write_text(resource_dir / "version.json", R"({"last_updated":"v1"})");

    std::string client = "Official";
    std::int64_t now = kOfficialBeforeMonday;
    StageCatalog catalog(resource_dir, [&] { return client; }, [&] { return now; });

    const Json sunday = catalog.snapshot();
    CHECK(sunday.at("now") == now);
    CHECK(sunday.at("client_type") == "Official");
    CHECK(sunday.at("server") == "CN");
    CHECK(sunday.at("day_of_week") == 7);
    CHECK(sunday.at("activity_data").at("available") == false);
    CHECK(sunday.at("activity_data").at("source") == "none");
    CHECK(sunday.at("resource_collection").is_null());
    CHECK(sunday.at("activities").empty());

    const auto& rows = sunday.at("stages");
    REQUIRE(rows.size() == 19);
    CHECK(rows.at(0).at("value") == "1-7");
    CHECK(rows.at(3).at("value") == "CE");
    CHECK(rows.at(7).at("value") == "SK");
    CHECK(rows.at(16).at("value") == "Annihilation");
    CHECK(rows.at(17).at("value") == "OF-1");

    CHECK(find_stage(sunday, "1-7").at("stage_id") == "main_01-07");
    CHECK(find_stage(sunday, "1-7").at("ap_cost") == 6);
    // 12-17-HARD 去 -HARD 取 tough_ 行
    CHECK(find_stage(sunday, "12-17-HARD").at("stage_id") == "tough_12-15");
    CHECK(find_stage(sunday, "12-17-HARD").at("ap_cost") == 21);
    // 无编号 CE 不拿 CE-6 的 stage_id/ap_cost
    CHECK(find_stage(sunday, "CE").at("stage_id").is_null());
    CHECK(find_stage(sunday, "CE").at("ap_cost").is_null());
    CHECK(find_stage(sunday, "Annihilation").at("stage_id").is_null());
    CHECK(find_stage(sunday, "Annihilation").at("label_key") == "TaskQueue.Annihilation.Mode");

    // 周日：CE 开，SK 关，LS 每天开
    CHECK(find_stage(sunday, "CE").at("status") == "open");
    CHECK(find_stage(sunday, "SK").at("status") == "closed_today");
    CHECK(find_stage(sunday, "LS").at("status") == "open");
    // 隐藏常驻活动关保留且 hidden=true
    CHECK(find_stage(sunday, "OF-1").at("hidden") == true);
    CHECK(find_stage(sunday, "OF-F3").at("hidden") == true);
    CHECK(find_stage(sunday, "OF-F3").at("stage_id") == "a003_f03_perm");
    CHECK(find_stage(sunday, "OF-F3").at("ap_cost") == 15);

    // 跨鹰历 04:00 到周一：CE 关、AP 开、SK 开
    now = kOfficialMonday;
    const Json monday = catalog.snapshot();
    CHECK(monday.at("day_of_week") == 1);
    CHECK(find_stage(monday, "CE").at("status") == "closed_today");
    CHECK(find_stage(monday, "AP").at("status") == "open");
    CHECK(find_stage(monday, "SK").at("status") == "open");

    // client_type 切换立即反映到 server 与时区星期
    client = "YoStarEN";
    now = 1798369200000LL; // UTC 2026-12-27 11:00 → YoStarEN 周日
    const Json en = catalog.snapshot();
    CHECK(en.at("server") == "US");
    CHECK(en.at("day_of_week") == 7);
    client = "Bilibili";
    CHECK(catalog.snapshot().at("server") == "CN");
    client = "txwy";
    CHECK(catalog.snapshot().at("server") == "ZH_TW");

    // WPF 查询能力：CE 无编号在 API 中 stage_id/ap_cost 为 null，但 ap_cost_for 给下界
    CHECK(catalog.ap_cost_for("CE") == 36);
}

TEST_CASE("StageCatalog 缓存失效：version.json 提交标记、mtime 兜底与损坏容错")
{
    TempDir tmp;
    const auto resource_dir = tmp.path / "resource";
    write_text(resource_dir / "version.json", R"({"last_updated":"v1"})");
    const auto stages_path = resource_dir / "stages.json";
    write_text(stages_path, R"([{"code":"1-7","stageId":"old_id","apCost":6}])");

    std::int64_t now = kOfficialMonday;
    StageCatalog catalog(resource_dir, [] { return std::string("Official"); }, [&] { return now; });
    CHECK(find_stage(catalog.snapshot(), "1-7").at("stage_id") == "old_id");

    // 模拟 zip 解压保留 mtime：恢复 stages.json 原 mtime，仅 version.json 变化 → 必须刷新。
    const auto original_mtime = std::filesystem::last_write_time(stages_path);
    write_text(stages_path, R"([{"code":"1-7","stageId":"new_id","apCost":7}])");
    std::filesystem::last_write_time(stages_path, original_mtime);
    write_text(resource_dir / "version.json", R"({"last_updated":"v2"})");
    CHECK(find_stage(catalog.snapshot(), "1-7").at("stage_id") == "new_id");

    // 顶层非数组损坏：保留旧有效内存数据，不崩溃
    write_text(stages_path, R"({"broken":true})");
    CHECK(find_stage(catalog.snapshot(), "1-7").at("stage_id") == "new_id");

    // 无 version.json 时手工改动 stages.json（mtime 变化）也能触发重读
    std::filesystem::remove(resource_dir / "version.json");
    catalog.snapshot(); // 记录无 version.json 时的指纹基线（当前 stages 为损坏内容）
    const auto later = std::filesystem::file_time_type::clock::now() + std::chrono::hours(1);
    std::filesystem::last_write_time(stages_path, later);
    write_text(stages_path, R"([{"code":"1-7","stageId":"mtime_id","apCost":6}])");
    std::filesystem::last_write_time(stages_path, later + std::chrono::hours(1));
    CHECK(find_stage(catalog.snapshot(), "1-7").at("stage_id") == "mtime_id");

    // stages.json 被删除：元数据清空，骨架仍在
    std::filesystem::remove(stages_path);
    const Json missing = catalog.snapshot();
    CHECK(missing.at("stages").size() == 19);
    CHECK(find_stage(missing, "1-7").at("stage_id").is_null());

    // 空 resource_dir（未探测到 core 目录）不崩溃
    StageCatalog empty_catalog({ }, [] { return std::string("Official"); });
    CHECK(empty_catalog.snapshot().at("stages").size() == 19);
    CHECK(!empty_catalog.ap_cost_for("CE").has_value());
}

TEST_CASE("HTTP：GET /api/resources/stages 经 bind_resources_api 返回 200 与契约字段")
{
    TempDir tmp;
    write_text(tmp.path / "stages.json", R"([{"code":"1-7","stageId":"main_01-07","apCost":6}])");
    RecruitTagCatalog tags(tmp.path, [] { return std::string("Official"); });
    OperatorCatalog operators(tmp.path, [] { return std::string("Official"); });
    ItemCatalog items(tmp.path, [] { return std::string("Official"); });
    StageCatalog stages(tmp.path, [] { return std::string("Official"); }, [] { return kOfficialMonday; });

    maaweb::webui::http::HttpServerConfig config;
    maaweb::webui::http::bind_resources_api(config, tags, operators, items, stages);
    config.listen.host = "127.0.0.1";
    const int port = free_loopback_port();
    config.listen.port = port;
    REQUIRE(port > 0);

    maaweb::webui::http::HttpServer server(std::move(config));
    REQUIRE(server.start());
    {
        httplib::Client client("127.0.0.1", port);
        client.set_connection_timeout(std::chrono::seconds(2));
        client.set_read_timeout(std::chrono::seconds(2));
        const auto res = client.Get("/api/resources/stages");
        REQUIRE(res);
        CHECK(res->status == 200);
        CHECK(res->get_header_value("Content-Type") == "application/json");
        const Json body = Json::parse(res->body);
        CHECK(body.at("now") == kOfficialMonday);
        CHECK(body.at("day_of_week") == 1);
        CHECK(body.at("stages").size() == 19);
        CHECK(find_stage(body, "1-7").at("stage_id") == "main_01-07");
        CHECK(find_stage(body, "1-7").at("ap_cost") == 6);
    }
    server.stop();
}
