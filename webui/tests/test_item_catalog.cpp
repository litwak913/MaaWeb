#include "resources/item_catalog.h"
#include "catalog_png.h"
#include "test_util.h"

namespace {
using maaweb::test::TempDir;
using maaweb::test::kTestPng;
using maaweb::test::write_text;
using maaweb::webui::resources::ItemCatalog;
using Json = nlohmann::json;
constexpr auto official = [] { return "Official"; };
} // namespace

TEST_CASE("物品目录：基础与外服 ID 并集、掉落过滤、排序、客户端切换和缓存失效")
{
    TempDir tmp;
    std::string client = "Bilibili";
    ItemCatalog catalog(tmp.path, [&] { return client; });
    CHECK(catalog.snapshot().at("available") == false);
    const auto base = tmp.path / "item_index.json";
    const auto en = tmp.path / "global/YoStarEN/resource/item_index.json";
    write_text(base, R"({
        "30012":{"name":"固源岩","sortId":1,"classifyType":"MATERIAL","rarity":0,"formula":{"30011":3,"bad":-1}},
        "3213":{"name":"双芯片","sortId":1},
        "A_2":{"name":"活动物品","sortId":-10},
        "../bad":{"name":"非法路径"}, "empty":{"name":" "}, "bad":false
    })");
    write_text(en, R"({"30012":{"name":"Orirock Cube"},"event-1":{"name":"Event item"}})");
    const auto rows = catalog.snapshot().at("items");
    REQUIRE(rows.size() == 4);
    CHECK(rows.at(0).at("id") == "A_2");
    CHECK(rows.at(0).at("drop_candidate") == false);
    CHECK(rows.at(0).at("rarity").is_null());
    CHECK(rows.at(1).at("id") == "30012");
    CHECK(rows.at(1).at("drop_candidate") == true);
    CHECK(rows.at(1).at("rarity") == 0);
    CHECK(rows.at(1).at("classify_type") == "MATERIAL");
    CHECK(rows.at(1).at("formula") == Json::parse(R"({"30011":3})"));
    CHECK(rows.at(1).at("client_name") == "固源岩");
    CHECK(rows.at(2).at("drop_candidate") == false);
    CHECK(rows.at(3).at("available_in_client") == false);
    client = "YoStarEN";
    const auto translated = catalog.snapshot().at("items");
    CHECK(translated.at(1).at("client_name") == "Orirock Cube");
    CHECK(translated.at(3).at("available_in_client") == true);
    CHECK(translated.at(0).at("available_in_client") == false);
    CHECK(translated.at(0).at("client_name") == "活动物品");
    write_text(base, "broken");
    CHECK(catalog.snapshot().at("source") == "global");
    write_text(en, "{}");
    CHECK(catalog.snapshot().at("source") == "none");
}

TEST_CASE("物品目录：图标只按已收录 ID 读取并验证 PNG")
{
    TempDir tmp;
    ItemCatalog catalog(tmp.path, official);
    write_text(tmp.path / "item_index.json", R"({"30012":{"name":"固源岩","icon":"../bad.png"}})");
    CHECK(catalog.snapshot().at("items").at(0).at("has_icon") == false);
    const auto file = tmp.path / "template/items/30012.png";
    const auto target = file.parent_path() / "4001.png";
    write_text(file, kTestPng);
    CHECK(catalog.snapshot().at("items").at(0).at("has_icon") == true);
    REQUIRE(catalog.icon("30012") == kTestPng);
    CHECK_FALSE(catalog.icon("../30012"));
    write_text(target, kTestPng);
    CHECK_FALSE(catalog.icon("4001"));
    write_text(file, "bad");
    CHECK_FALSE(catalog.icon("30012"));
    REQUIRE(std::filesystem::remove(file));
    if (maaweb::test::create_png_symlink(target, file)) {
        CHECK_FALSE(catalog.icon("30012"));
    }
}

TEST_CASE("物品目录：真实 core 的固源岩与 PNG" * doctest::test_suite("native"))
{
    ItemCatalog catalog(maaweb::test::native_core_dir().value() / "resource", official);
    const auto rows = catalog.snapshot().at("items");
    const auto rock = std::ranges::find_if(rows, [](const auto& item) { return item.at("id") == "30012"; });
    REQUIRE(rock != rows.end());
    CHECK(rock->at("name") == "固源岩");
    CHECK(rock->at("drop_candidate") == true);
    CHECK(catalog.icon("30012").has_value());
}
