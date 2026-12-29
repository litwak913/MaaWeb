// 公招 Tag 词典纯构建与缓存契约测试（011 P2.0 公招 Tag 字典切片）。
#include "resources/recruit_tag_catalog.h"
#include "test_util.h"

#include <doctest/doctest.h>
#include <nlohmann/json.hpp>

#include <array>
#include <barrier>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <future>
#include <string>
#include <system_error>
#include <vector>

namespace {

namespace resources = maaweb::webui::resources;

using maaweb::test::TempDir;

// MaaWpfGui RecruitTaskUserControlModel._autoRecruitTagList，按界面展示顺序。
const std::vector<std::string> kWpfPreferTags {
    "近战位", "远程位", "先锋干员", "近卫干员", "狙击干员", "重装干员", "医疗干员", "辅助干员",
    "术师干员", "治疗", "费用回复", "输出", "生存", "群攻", "防护", "减速",
};

void write_json_file(const std::filesystem::path& path, const nlohmann::json& doc)
{
    std::filesystem::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << doc.dump();
}

void write_raw_file(const std::filesystem::path& path, const std::string& text)
{
    std::filesystem::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << text;
}

nlohmann::json base_tags_fixture()
{
    nlohmann::json tags = nlohmann::json::object();
    for (const auto& id : kWpfPreferTags) {
        tags[id] = id;
    }
    tags["支援机械"] = "支援机械";
    tags["高级资深干员"] = "高级资深干员";
    tags["资深干员"] = "资深干员";
    tags["元素"] = "元素";
    tags["男性干员"] = "男性干员";
    tags["女性干员"] = "女性干员";
    tags["削弱"] = "削弱";
    tags["爆发"] = "爆发";
    tags["快速复活"] = "快速复活";
    tags["召唤"] = "召唤";
    tags["控场"] = "控场";
    tags["新手"] = "新手";
    tags["特种干员"] = "特种干员";
    tags["位移"] = "位移";
    return tags;
}

const nlohmann::json* find_tag(const nlohmann::json& snapshot, const std::string& id)
{
    for (const auto& item : snapshot.at("tags")) {
        if (item.at("id") == id) {
            return &item;
        }
    }
    return nullptr;
}

void write_label_file(const std::filesystem::path& resource_dir,
    const std::filesystem::path& relative, const std::string& prefix,
    const nlohmann::json& base_tags)
{
    nlohmann::json tags = nlohmann::json::object();
    for (const auto& item : base_tags.items()) {
        tags[item.key()] = prefix + item.key();
    }
    write_json_file(resource_dir / relative, nlohmann::json { { "tags", tags } });
}

void make_full_fixture(const std::filesystem::path& resource_dir,
    const nlohmann::json& cn_tags)
{
    write_json_file(resource_dir / "recruitment.json", { { "tags", cn_tags } });
    write_label_file(resource_dir, "global/txwy/resource/recruitment.json", "TW:", cn_tags);
    write_label_file(resource_dir, "global/YoStarEN/resource/recruitment.json", "EN:", cn_tags);
    write_label_file(resource_dir, "global/YoStarJP/resource/recruitment.json", "JP:", cn_tags);
    write_label_file(resource_dir, "global/YoStarKR/resource/recruitment.json", "KR:", cn_tags);
}

} // namespace

TEST_CASE("公招 Tag 词典：CN 基础资源与候选集/过滤规则")
{
    TempDir tmp;
    const auto resource_dir = tmp.path / "resource";
    nlohmann::json tags = base_tags_fixture();
    const std::size_t expected_count = tags.size();
    tags[""] = "空键不应入选";
    tags["空值词条"] = "";
    tags["数字词条"] = 123;
    make_full_fixture(resource_dir, tags);

    for (const std::string_view client_type : { "Official", "Bilibili" }) {
        const nlohmann::json snap
            = resources::build_recruit_tags_snapshot(resource_dir, client_type);
        REQUIRE(snap.at("available") == true);
        CHECK(snap.at("source") == "base");
        CHECK(snap.at("client_type") == client_type);
        REQUIRE(snap.at("tags").is_array());
        CHECK(snap.at("tags").size() == expected_count);

        const auto* treat = find_tag(snap, "治疗");
        REQUIRE(treat != nullptr);
        CHECK(treat->at("client_name") == "治疗");
        CHECK(treat->at("labels").at("zh-cn") == "治疗");
        CHECK(treat->at("labels").at("en-us") == "EN:治疗");
        CHECK(treat->at("labels").at("zh-tw") == "TW:治疗");
        CHECK(treat->at("labels").at("ja-jp") == "JP:治疗");
        CHECK(treat->at("labels").at("ko-kr") == "KR:治疗");

        CHECK(find_tag(snap, "") == nullptr);
        CHECK(find_tag(snap, "空值词条") == nullptr);
        CHECK(find_tag(snap, "数字词条") == nullptr);

        CHECK(snap.at("prefer_tag_ids") == kWpfPreferTags);
        CHECK(find_tag(snap, "支援机械") != nullptr);
    }
}

TEST_CASE("公招 Tag 词典：外服使用本地化词条，缺失的倾向候选按原顺序剔除")
{
    TempDir tmp;
    const auto resource_dir = tmp.path / "resource";
    const nlohmann::json base_tags = base_tags_fixture();
    make_full_fixture(resource_dir, base_tags);
    auto en_tags = base_tags;
    en_tags["治疗"] = "Healing";
    en_tags.erase("远程位");
    en_tags.erase("输出");
    write_json_file(resource_dir / "global/YoStarEN/resource/recruitment.json",
        { { "tags", en_tags } });

    const nlohmann::json snap
        = resources::build_recruit_tags_snapshot(resource_dir, "YoStarEN");
    REQUIRE(snap.at("available") == true);
    CHECK(snap.at("source") == "global");
    CHECK(snap.at("client_type") == "YoStarEN");

    const auto* treat = find_tag(snap, "治疗");
    REQUIRE(treat != nullptr);
    CHECK(treat->at("id") == "治疗");
    CHECK(treat->at("client_name") == "Healing");
    CHECK(treat->at("labels").at("zh-cn") == "治疗");
    CHECK(treat->at("labels").at("en-us") == "Healing");

    auto expected = kWpfPreferTags;
    std::erase(expected, "远程位");
    std::erase(expected, "输出");
    CHECK(snap.at("prefer_tag_ids") == expected);
}

TEST_CASE("公招 Tag 词典：显示语言标签独立回退 client_name")
{
    TempDir tmp;
    const auto resource_dir = tmp.path / "resource";
    nlohmann::json base_tags = base_tags_fixture();
    make_full_fixture(resource_dir, base_tags);

    SUBCASE("en-us 显示文件缺 key / 空值时回退客户端词条文本")
    {
        nlohmann::json en_label_tags = base_tags;
        en_label_tags.erase("治疗");
        en_label_tags["近战位"] = "";
        write_json_file(resource_dir / "global/YoStarEN/resource/recruitment.json",
            nlohmann::json { { "tags", en_label_tags } });

        // 客户端用 JP，en-us 纯粹作为显示语言来源，不影响客户端词条集
        const nlohmann::json snap
            = resources::build_recruit_tags_snapshot(resource_dir, "YoStarJP");
        REQUIRE(snap.at("available") == true);
        const auto* treat = find_tag(snap, "治疗");
        const auto* melee = find_tag(snap, "近战位");
        REQUIRE(treat != nullptr);
        REQUIRE(melee != nullptr);
        CHECK(treat->at("client_name") == "JP:治疗");
        CHECK(treat->at("labels").at("en-us") == "JP:治疗");
        CHECK(melee->at("labels").at("en-us") == "JP:近战位");
        CHECK(treat->at("labels").at("zh-cn") == "治疗");
    }

    SUBCASE("根 recruitment.json 缺失时外服仍可用，zh-cn 标签回退")
    {
        std::filesystem::remove(resource_dir / "recruitment.json");
        const nlohmann::json snap
            = resources::build_recruit_tags_snapshot(resource_dir, "YoStarJP");
        REQUIRE(snap.at("available") == true);
        CHECK(snap.at("source") == "global");
        const auto* treat = find_tag(snap, "治疗");
        REQUIRE(treat != nullptr);
        CHECK(treat->at("client_name") == "JP:治疗");
        CHECK(treat->at("labels").at("zh-cn") == "JP:治疗");
    }

    SUBCASE("ko-kr 显示文件 JSON 损坏只影响 ko-kr 标签")
    {
        write_raw_file(resource_dir / "global/YoStarKR/resource/recruitment.json",
            "{ broken json");
        const nlohmann::json snap
            = resources::build_recruit_tags_snapshot(resource_dir, "Official");
        REQUIRE(snap.at("available") == true);
        const auto* treat = find_tag(snap, "治疗");
        REQUIRE(treat != nullptr);
        CHECK(treat->at("labels").at("ko-kr") == "治疗");
        CHECK(treat->at("labels").at("en-us") == "EN:治疗");
    }
}

TEST_CASE("公招 Tag 词典：txwy 缺少男女干员词条按客户端文件裁剪")
{
    TempDir tmp;
    const auto resource_dir = tmp.path / "resource";
    nlohmann::json base_tags = base_tags_fixture();
    make_full_fixture(resource_dir, base_tags);

    nlohmann::json tw_tags = base_tags;
    tw_tags.erase("男性干员");
    tw_tags.erase("女性干员");
    const std::size_t tw_count = tw_tags.size();
    for (auto& item : tw_tags.items()) {
        item.value() = "繁體:" + item.key();
    }
    write_json_file(resource_dir / "global/txwy/resource/recruitment.json",
        nlohmann::json { { "tags", tw_tags } });

    const nlohmann::json snap
        = resources::build_recruit_tags_snapshot(resource_dir, "txwy");
    REQUIRE(snap.at("available") == true);
    CHECK(snap.at("source") == "global");
    CHECK(snap.at("tags").size() == tw_count);
    CHECK(find_tag(snap, "男性干员") == nullptr);
    CHECK(find_tag(snap, "女性干员") == nullptr);
    CHECK(snap.at("prefer_tag_ids") == kWpfPreferTags);
    const auto* treat = find_tag(snap, "治疗");
    REQUIRE(treat != nullptr);
    CHECK(treat->at("client_name") == "繁體:治疗");
    CHECK(treat->at("labels").at("zh-tw") == "繁體:治疗");
    CHECK(treat->at("labels").at("zh-cn") == "治疗");
}

TEST_CASE("公招 Tag 词典：客户端词条文件不可用统一降级 available=false")
{
    TempDir tmp;
    const auto resource_dir = tmp.path / "resource";

    SUBCASE("空 resource_dir 与不存在目录")
    {
        const auto s1 = resources::build_recruit_tags_snapshot({ }, "Official");
        CHECK(s1 == nlohmann::json {
                  { "available", false },
                  { "source", "none" },
                  { "client_type", "Official" },
                  { "tags", nlohmann::json::array() },
                  { "prefer_tag_ids", nlohmann::json::array() },
              });
        const auto s2 = resources::build_recruit_tags_snapshot(
            tmp.path / "missing" / "resource", "YoStarEN");
        CHECK(s2.at("available") == false);
        CHECK(s2.at("source") == "none");
        CHECK(s2.at("client_type") == "YoStarEN");
        CHECK(s2.at("tags").empty());
    }

    SUBCASE("客户端文件缺失")
    {
        std::filesystem::create_directories(resource_dir);
        const auto s = resources::build_recruit_tags_snapshot(resource_dir, "Official");
        CHECK(s.at("available") == false);
        CHECK(s.at("tags").empty());
    }

    const auto client_path = resource_dir / "global/YoStarEN/resource/recruitment.json";

    SUBCASE("客户端 JSON 损坏")
    {
        write_raw_file(client_path, "{\"tags\":");
        const auto s = resources::build_recruit_tags_snapshot(resource_dir, "YoStarEN");
        CHECK(s.at("available") == false);
        CHECK(s.at("source") == "none");
        CHECK(s.at("tags").empty());
        CHECK(s.at("prefer_tag_ids").empty());
    }

    SUBCASE("tags 非对象")
    {
        write_json_file(client_path, nlohmann::json { { "tags", nlohmann::json::array() } });
        const auto s = resources::build_recruit_tags_snapshot(resource_dir, "YoStarEN");
        CHECK(s.at("available") == false);
    }

    SUBCASE("tags 为空对象或全部值无效")
    {
        write_json_file(client_path, nlohmann::json { { "tags", nlohmann::json::object() } });
        CHECK(resources::build_recruit_tags_snapshot(resource_dir, "YoStarEN")
                  .at("available")
            == false);

        write_json_file(client_path,
            nlohmann::json { { "tags", { { "空", "" }, { "数值", 1 } } } });
        CHECK(resources::build_recruit_tags_snapshot(resource_dir, "YoStarEN")
                  .at("available")
            == false);
    }
}

TEST_CASE("RecruitTagCatalog 缓存失效与 client_type 切换")
{
    TempDir tmp;
    const auto resource_dir = tmp.path / "resource";
    nlohmann::json base_tags = base_tags_fixture();
    make_full_fixture(resource_dir, base_tags);

    std::string current_client = "Official";
    resources::RecruitTagCatalog catalog(
        resource_dir, [&current_client] { return current_client; });

    const nlohmann::json first = catalog.snapshot();
    REQUIRE(first.at("available") == true);
    CHECK(first.at("client_type") == "Official");

    // 先写入新增字段建立基准，再对相同字节长度内容仅推进 mtime，验证指纹不只看 size
    nlohmann::json edited_base = base_tags;
    edited_base["测试英文"] = "AlphaOne";
    write_json_file(resource_dir / "recruitment.json", { { "tags", edited_base } });

    nlohmann::json step2 = catalog.snapshot();
    const auto* found_alpha = find_tag(step2, "测试英文");
    REQUIRE(found_alpha != nullptr);
    CHECK(found_alpha->at("client_name") == "AlphaOne");

    // 等长替换 AlphaOne(8) -> BetaTwo2(8)，显式推进 mtime
    edited_base["测试英文"] = "BetaTwo2";
    write_json_file(resource_dir / "recruitment.json", { { "tags", edited_base } });
    std::error_code ec;
    const auto old_mtime = std::filesystem::last_write_time(
        resource_dir / "recruitment.json", ec);
    REQUIRE_FALSE(ec);
    std::filesystem::last_write_time(resource_dir / "recruitment.json",
        old_mtime + std::chrono::seconds(10), ec);
    REQUIRE_FALSE(ec);

    const nlohmann::json step3 = catalog.snapshot();
    const auto* found_beta = find_tag(step3, "测试英文");
    REQUIRE(found_beta != nullptr);
    CHECK(found_beta->at("client_name") == "BetaTwo2");

    current_client = "YoStarEN";
    const nlohmann::json en_snap = catalog.snapshot();
    CHECK(en_snap.at("client_type") == "YoStarEN");
    CHECK(en_snap.at("source") == "global");

    current_client = "Official";
    const nlohmann::json back_snap = catalog.snapshot();
    CHECK(back_snap == step3);
}

TEST_CASE("RecruitTagCatalog：多个线程首次读取同一客户端时均返回完整快照")
{
    TempDir tmp;
    make_full_fixture(tmp.path, base_tags_fixture());
    std::string current_client;
    resources::RecruitTagCatalog catalog(tmp.path, [&] { return current_client; });

    for (const auto* client : { "Official", "YoStarEN" }) {
        current_client = client;
        CAPTURE(current_client);
        // 直接从文件构建参照，不预热 catalog。所有读取结束后才切换客户端。
        const auto expected = resources::build_recruit_tags_snapshot(tmp.path, current_client);
        REQUIRE(expected.at("available") == true);
        std::array<std::future<nlohmann::json>, 8> readers;
        std::barrier start(readers.size());
        for (auto& reader : readers) {
            reader = std::async(std::launch::async, [&] {
                start.arrive_and_wait();
                return catalog.snapshot();
            });
        }
        for (auto& reader : readers) {
            CHECK(reader.get() == expected);
        }
    }
}

TEST_CASE("RecruitTagCatalog 缺少客户端时不读取空路径拼出的词典")
{
    TempDir tmp;
    write_json_file(tmp.path / "global/resource/recruitment.json", { { "tags", base_tags_fixture() } });
    resources::RecruitTagCatalog catalog(tmp.path, { });
    CHECK(catalog.snapshot().at("available") == false);
}

TEST_CASE("公招 Tag 词典：真实 core 资源冒烟" * doctest::test_suite("native"))
{
    const auto core_dir = maaweb::test::native_core_dir().value();
    REQUIRE_FALSE(core_dir.empty());
    const auto resource_dir = core_dir / "resource";
    const auto recruitment = resource_dir / "recruitment.json";
    REQUIRE_MESSAGE(std::filesystem::is_regular_file(recruitment), recruitment.string());

    const nlohmann::json cn = resources::build_recruit_tags_snapshot(resource_dir, "Official");
    REQUIRE(cn.at("available") == true);
    CHECK(cn.at("source") == "base");
    CHECK(cn.at("prefer_tag_ids") == kWpfPreferTags);
    for (const auto& item : cn.at("prefer_tag_ids")) {
        CHECK(find_tag(cn, item.get<std::string>()) != nullptr);
    }

    if (std::filesystem::is_regular_file(
            resource_dir / "global/YoStarEN/resource/recruitment.json")) {
        const nlohmann::json en
            = resources::build_recruit_tags_snapshot(resource_dir, "YoStarEN");
        REQUIRE(en.at("available") == true);
        CHECK(en.at("source") == "global");
        const auto* treat = find_tag(en, "治疗");
        REQUIRE(treat != nullptr);
        CHECK(treat->at("client_name") == "Healing");
    }
}
