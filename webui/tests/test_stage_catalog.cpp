#include "http/http_api.h"
#include "http/http_server.h"
#include "net/http_client.h"
#include "resources/activity_source.h"
#include "resources/infrast_plan_store.h"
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
using maaweb::webui::resources::activity_status;
using maaweb::webui::resources::ActivitySourceOptions;
using maaweb::webui::resources::ActivityWindow;
using maaweb::webui::resources::InfrastPlanStore;
using maaweb::webui::resources::ItemCatalog;
using maaweb::webui::resources::lookup_ap_cost;
using maaweb::webui::resources::migrate_legacy_resource_stage;
using maaweb::webui::resources::OperatorCatalog;
using maaweb::webui::resources::parse_stage_activity;
using maaweb::webui::resources::parse_stages_json;
using maaweb::webui::resources::RecruitTagCatalog;
using maaweb::webui::resources::StageActivitySource;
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

std::int64_t civil_ms(int y, unsigned m, unsigned d, int h, int min, int s, int tz)
{
    const std::chrono::year_month_day ymd { std::chrono::year(y), std::chrono::month(m), std::chrono::day(d) };
    const std::chrono::sys_days days(ymd);
    return (days.time_since_epoch().count() * 86'400LL + h * 3600LL + min * 60LL + s - tz * 3600LL) * 1000LL;
}

std::string rich_activity_json()
{
    // 故意让 ZGroup 排在 AGroup 前，验证 ordered_json → vector 不丢 API 顺序。
    return R"({
      "Official": {
        "resourceCollection": {
          "Tip": "资源收集", "UtcStartTime": "2026/12/28 00:00:00",
          "UtcExpireTime": "2026/12/29 00:00:00", "TimeZone": 8
        },
        "sideStoryStage": {
          "ZGroup": {
            "MinimumRequired": "v6.14.0",
            "Activity": {
              "Tip": "TipZ", "StageName": "活动Z", "UtcStartTime": "2026/12/20 00:00:00",
              "UtcExpireTime": "2027/01/05 00:00:00", "TimeZone": 8
            },
            "Stages": [
              {"Display":"ZS-1展示","Value":"ZS-1","Drop":"3001"},
              {"Display":"撞常驻","Value":"1-7","Drop":"dup"},
              {"Display":"重复","Value":"ZS-1"}
            ]
          },
          "AGroup": {
            "minimumRequired": "v6.15.0",
            "activity": {
              "Tip": "TipA", "StageName": "活动A", "UtcStartTime": "2026/12/29 00:00:00",
              "UtcExpireTime": "2027/01/10 00:00:00", "TimeZone": 8
            },
            "stages": [
              {"Display":"AS-1","Value":"AS-1","MinimumRequired":"v6.16.0"},
              {"Value":"AS-NODISP","Drop":42}
            ]
          },
          "ExpiredGroup": {
            "Activity": {
              "Tip": "已过","StageName":"过期活动","UtcStartTime":"2026/12/01 00:00:00",
              "UtcExpireTime":"2026/12/20 00:00:00","TimeZone":8
            },
            "Stages": [{"Display":"EXP-1","Value":"EXP-1"}]
          },
          "EmptyGroup": {
            "Activity": {
              "Tip":"空","StageName":"空组","UtcStartTime":"2026/12/01 00:00:00",
              "UtcExpireTime":"2026/12/31 00:00:00","TimeZone":8
            }
          },
          "BadDateGroup": {
            "Activity": {
              "Tip":"坏","StageName":"坏日期","UtcStartTime":"2026/02/30 00:00:00",
              "UtcExpireTime":"2026/12/31 00:00:00","TimeZone":8
            },
            "Stages": [{"Display":"BAD","Value":"BAD-1"}]
          },
          "BadTzGroup": {
            "Activity": {
              "Tip":"坏","StageName":"坏时区","UtcStartTime":"2026/12/01 00:00:00",
              "UtcExpireTime":"2026/12/31 00:00:00","TimeZone":15
            },
            "Stages": [{"Display":"BADTZ","Value":"BADTZ-1"}]
          }
        },
        "miniGame": [{"Value":"MG-1","MinimumRequired":"v6.14.0"}]
      },
      "YoStarEN": {
        "sideStoryStage": {
          "EN": {
            "Activity": {
              "Tip":"EN tip","StageName":"EN name","UtcStartTime":"2026/01/01 00:00:00",
              "UtcExpireTime":"2027/01/01 00:00:00","TimeZone":-7
            },
            "Stages": [{"Display":"EN-1","Value":"EN-1"}]
          }
        }
      }
    })";
}

struct LambdaTransport : maaweb::webui::net::HttpTransport {
    std::function<maaweb::webui::net::HttpResponse(const maaweb::webui::net::HttpRequest&)> fn;

    maaweb::webui::net::HttpResponse send(const maaweb::webui::net::HttpRequest& req,
        std::stop_token) override
    {
        return fn(req);
    }
};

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

TEST_CASE("StageActivity 纯解析：时区换算、边界状态、MinimumRequired 保留与容错跳过")
{
    const ActivityWindow w { "", "", 1000, 2000 };
    CHECK(activity_status(w, 999) == "upcoming");
    CHECK(activity_status(w, 1000) == "upcoming"); // 等于 start 未开放
    CHECK(activity_status(w, 1001) == "open");
    CHECK(activity_status(w, 1999) == "open");
    CHECK(activity_status(w, 2000) == "expired"); // 等于 expire 已过期

    std::string error;
    const auto parsed = parse_stage_activity(rich_activity_json(), &error);
    REQUIRE_MESSAGE(parsed.has_value(), error);
    CHECK(parsed->find_section("Bilibili") == parsed->find_section("Official"));
    CHECK(parsed->find_section("unknown") == parsed->find_section("Official"));

    const auto* cn = parsed->find_section("Official");
    REQUIRE(cn != nullptr);
    REQUIRE(cn->resource_collection.has_value());
    CHECK(cn->resource_collection->start_at_ms == civil_ms(2026, 12, 28, 0, 0, 0, 8));
    CHECK(cn->resource_collection->expire_at_ms == civil_ms(2026, 12, 29, 0, 0, 0, 8));
    // BadDateGroup / BadTzGroup 被跳过，其余 4 组按原始顺序保留。
    REQUIRE(cn->side_stories.size() == 4);
    CHECK(cn->side_stories[0].id == "ZGroup");
    CHECK(cn->side_stories[1].id == "AGroup");
    CHECK(cn->side_stories[2].id == "ExpiredGroup");
    CHECK(cn->side_stories[3].id == "EmptyGroup");
    CHECK(cn->side_stories[1].stages.size() == 2);
    CHECK(cn->side_stories[0].stages[0].minimum_required == "v6.14.0");
    CHECK(cn->side_stories[1].stages[0].minimum_required == "v6.16.0"); // 关级覆盖组级
    CHECK(cn->side_stories[1].stages[1].minimum_required == "v6.15.0"); // 回落 lowercase 组级
    CHECK(cn->side_stories[1].stages[1].drop == std::nullopt);
    CHECK(cn->side_stories[1].stages[1].display == "AS-NODISP"); // Display 缺失回落 Value
    CHECK(cn->mini_game.is_array());

    const auto* en = parsed->find_section("YoStarEN");
    REQUIRE(en != nullptr);
    CHECK(en->resource_collection == std::nullopt);
    CHECK(en->side_stories[0].activity.start_at_ms == civil_ms(2026, 1, 1, 0, 0, 0, -7));

    CHECK(!parse_stage_activity("[]").has_value());
    CHECK(!parse_stage_activity(R"({"error":"rate_limit"})").has_value());
    CHECK(parse_stage_activity(R"({"Official":{"sideStoryStage":{}}})").has_value());
}

TEST_CASE("StageCatalog 合并活动快照：resourceCollection 联动、排序、过期保留与客户端热切换")
{
    TempDir tmp;
    write_text(tmp.path / "stages.json", R"([{"code":"ZS-1","stageId":"act_zs_1","apCost":21}])");
    std::string client = "Official";
    std::int64_t now = civil_ms(2026, 12, 28, 12, 0, 0, 8); // 周一
    REQUIRE(yj_day_of_week(now, "Official") == 1);

    LambdaTransport transport;
    int calls = 0;
    transport.fn = [&](const maaweb::webui::net::HttpRequest&) {
        ++calls;
        maaweb::webui::net::HttpResponse res;
        res.transport_ok = true;
        res.status = 200;
        res.body = rich_activity_json();
        res.headers.emplace_back("etag", "\"rich-1\"");
        return res;
    };
    ActivitySourceOptions options; // cache_dir 空 = 仅内存，测试不写磁盘
    StageActivitySource source(&transport, options, [&] { return now; });
    StageCatalog catalog(tmp.path, [&] { return client; }, [&] { return now; }, &source);

    const Json snap = catalog.snapshot();
    CHECK(calls == 1);
    CHECK(snap.at("activity_data").at("available") == true);
    CHECK(snap.at("activity_data").at("source") == "network");
    CHECK(snap.at("activity_data").at("fetched_at") == now);
    CHECK(snap.at("activity_data").at("stale") == false);

    REQUIRE(snap.at("resource_collection").is_object());
    CHECK(snap.at("resource_collection").at("status") == "open");
    CHECK(snap.at("resource_collection").at("tip") == "资源收集");
    REQUIRE(snap.at("activities").size() == 4);
    CHECK(snap.at("activities").at(0).at("id") == "ZGroup");
    CHECK(snap.at("activities").at(0).at("status") == "open");
    CHECK(snap.at("activities").at(1).at("id") == "AGroup");
    CHECK(snap.at("activities").at(1).at("status") == "upcoming");
    CHECK(snap.at("activities").at(2).at("status") == "expired");
    CHECK(snap.at("activities").at(3).at("id") == "EmptyGroup");

    const auto& rows = snap.at("stages");
    REQUIRE(rows.size() == 19 + 4); // ZS-1, AS-1, AS-NODISP, EXP-1（撞常驻与重复值去重）
    CHECK(rows.at(19).at("value") == "ZS-1");
    CHECK(rows.at(20).at("value") == "AS-1");
    CHECK(rows.at(21).at("value") == "AS-NODISP");
    CHECK(rows.at(22).at("value") == "EXP-1");

    // 周一 CE / PR-C-1 平时不开放，resourceCollection 开放时强制 open。
    CHECK(find_stage(snap, "CE").at("status") == "open");
    CHECK(find_stage(snap, "PR-C-1").at("status") == "open");
    CHECK(find_stage(snap, "CE").at("activity_id").is_null());
    CHECK(find_stage(snap, "ZS-1").at("activity_id") == "ZGroup");
    CHECK(find_stage(snap, "ZS-1").at("stage_id") == "act_zs_1");
    CHECK(find_stage(snap, "ZS-1").at("ap_cost") == 21);
    CHECK(find_stage(snap, "ZS-1").at("drop") == "3001");
    CHECK(find_stage(snap, "AS-1").at("status") == "upcoming");
    CHECK(find_stage(snap, "EXP-1").at("status") == "expired");
    CHECK(find_stage(snap, "1-7").at("status") == "open");

    // 到周三：resourceCollection 过期，CE / PR-B-1 回落开放星期（周三均 closed_today）。
    now = civil_ms(2026, 12, 30, 12, 0, 0, 8);
    REQUIRE(yj_day_of_week(now, "Official") == 3);
    const Json wed = catalog.snapshot();
    CHECK(wed.at("resource_collection").at("status") == "expired");
    CHECK(find_stage(wed, "CE").at("status") == "closed_today");
    CHECK(find_stage(wed, "PR-B-1").at("status") == "closed_today");
    CHECK(find_stage(wed, "LS").at("status") == "open");
    CHECK(find_stage(wed, "1-7").at("status") == "open");

    // Bilibili 复用 Official 分节；切 YoStarEN 用已缓存的另一分节，无需再次联网。
    client = "Bilibili";
    const Json bili = catalog.snapshot();
    CHECK(bili.at("client_type") == "Bilibili");
    CHECK(bili.at("activities").size() == 4);

    client = "YoStarEN";
    const Json en = catalog.snapshot();
    CHECK(en.at("server") == "US");
    CHECK(en.at("resource_collection").is_null());
    REQUIRE(en.at("activities").size() == 1);
    CHECK(en.at("activities").at(0).at("id") == "EN");
    CHECK(en.at("stages").size() == 20);
    CHECK(find_stage(en, "EN-1").at("status") == "open");
    CHECK(calls == 1);

    // 无 source 时固定回退 activity_data.available=false。
    StageCatalog no_source(tmp.path, [] { return std::string("Official"); });
    CHECK(no_source.snapshot().at("activity_data").at("available") == false);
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
    InfrastPlanStore infrast_plans(tmp.path, tmp.path);
    maaweb::webui::http::bind_resources_api(config, tags, operators, items, stages, infrast_plans);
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

TEST_CASE("HTTP：GET /api/resources/stages 接入活动数据且契约字段类型正确")
{
    TempDir tmp;
    write_text(tmp.path / "stages.json", R"([{"code":"ZS-1","stageId":"act_zs_1","apCost":21}])");
    RecruitTagCatalog tags(tmp.path, [] { return std::string("Official"); });
    OperatorCatalog operators(tmp.path, [] { return std::string("Official"); });
    ItemCatalog items(tmp.path, [] { return std::string("Official"); });

    LambdaTransport transport;
    transport.fn = [](const maaweb::webui::net::HttpRequest&) {
        maaweb::webui::net::HttpResponse res;
        res.transport_ok = true;
        res.status = 200;
        res.body = rich_activity_json();
        return res;
    };
    const std::int64_t now = civil_ms(2026, 12, 28, 12, 0, 0, 8);
    StageActivitySource source(&transport, ActivitySourceOptions { }, [&] { return now; });
    StageCatalog stages(tmp.path, [] { return std::string("Official"); }, [&] { return now; }, &source);

    maaweb::webui::http::HttpServerConfig config;
    InfrastPlanStore infrast_plans(tmp.path, tmp.path);
    maaweb::webui::http::bind_resources_api(config, tags, operators, items, stages, infrast_plans);
    config.listen.host = "127.0.0.1";
    const int port = free_loopback_port();
    config.listen.port = port;
    REQUIRE(port > 0);

    maaweb::webui::http::HttpServer server(std::move(config));
    REQUIRE(server.start());
    {
        httplib::Client client("127.0.0.1", port);
        client.set_connection_timeout(std::chrono::seconds(2));
        client.set_read_timeout(std::chrono::seconds(5));
        const auto res = client.Get("/api/resources/stages");
        REQUIRE(res);
        CHECK(res->status == 200);
        const Json body = Json::parse(res->body);
        CHECK(body.at("now").is_number_integer());
        CHECK(body.at("activity_data").at("available").is_boolean());
        CHECK(body.at("activity_data").at("available") == true);
        CHECK(body.at("activity_data").at("source") == "network");
        CHECK(body.at("activity_data").at("fetched_at").is_number_integer());
        CHECK(body.at("activity_data").at("stale") == false);
        CHECK(body.at("resource_collection").is_object());
        CHECK(body.at("resource_collection").at("start_at").is_number_integer());
        CHECK(body.at("activities").is_array());
        CHECK(body.at("activities").size() == 4);
        CHECK(find_stage(body, "ZS-1").at("drop") == "3001");
        CHECK(find_stage(body, "AS-NODISP").at("drop").is_null());
        CHECK(find_stage(body, "EXP-1").at("status") == "expired");
    }
    server.stop();
}
