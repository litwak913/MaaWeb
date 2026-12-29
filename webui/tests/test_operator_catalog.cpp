#include "resources/operator_catalog.h"
#include "test_util.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <filesystem>
#include <string>
#include <string_view>

namespace {
using maaweb::test::TempDir;
using maaweb::test::write_text;
using maaweb::webui::resources::OperatorCatalog;
using Json = nlohmann::json;

Json amiya()
{
    return { { "name", "阿米娅" }, { "name_en", "Amiya" }, { "name_jp", "アーミヤ" },
        { "name_kr", "아미야" }, { "name_tw", "阿米婭" }, { "profession", "CASTER" },
        { "rarity", 5 }, { "sortIndex", 16 }, { "position", "RANGED" },
        { "subProfessionId", "corecaster" } };
}

void write_chars(const std::filesystem::path& root, const Json& chars)
{
    write_text(root / "battle_data.json", Json { { "chars", chars } }.dump());
}

constexpr auto official = [] { return "Official"; };
} // namespace

TEST_CASE("干员目录：职业、虚拟干员、非法条目、同名形态与排序")
{
    TempDir tmp;
    Json chars = {
        { "char_002_amiya", amiya() }, { "char_1001_amiya2", amiya() },
        { "char_1037_amiya3", amiya() }, { "char_504_rguard", amiya() },
        { "char_618_acrbot", amiya() }, { "trap_1", amiya() }, { "token_1", amiya() },
        { "char_../bad", amiya() }, { "char_bad", nullptr }, { "char_badrole", amiya() },
        { "char_badname", amiya() }, { "char_badstar", amiya() }
    };
    chars["char_badrole"]["profession"] = "TRAP";
    chars["char_badname"]["name"] = " ";
    chars["char_badstar"]["rarity"] = 7;
    chars["char_1001_amiya2"]["profession"] = "WARRIOR";
    chars["char_1037_amiya3"]["profession"] = "MEDIC";
    for (const auto* role : { "TANK", "SNIPER", "PIONEER", "SPECIAL", "SUPPORT" }) {
        auto& item = chars[std::string("char_") + role];
        item = amiya();
        item["profession"] = role;
        item["sortIndex"] = 1;
    }
    write_chars(tmp.path, chars);
    OperatorCatalog catalog(tmp.path, official);
    const auto snap = catalog.snapshot();
    CHECK(snap.at("available") == true);
    CHECK(snap.at("source") == "base");
    const auto& rows = snap.at("operators");
    REQUIRE(rows.size() == 8);
    CHECK(rows[0].at("id") == "char_PIONEER");
    CHECK(rows[5].at("id") == "char_002_amiya");
    CHECK(rows[6].at("id") == "char_1001_amiya2");
    CHECK(rows[7].at("id") == "char_1037_amiya3");
    for (auto i : { 5, 6, 7 }) {
        CHECK(rows[i].at("canonical_id") == "char_002_amiya");
    }
    CHECK(rows[5].at("sub_profession") == "corecaster");
    CHECK(rows[5].at("position") == "RANGED");
}

TEST_CASE("干员目录：游戏客户端、显示语言、未实装标记独立")
{
    TempDir tmp;
    auto item = amiya();
    item["name_en_unavailable"] = true;
    item["name_tw_unavailable"] = true;
    item["name_jp"] = "";
    write_chars(tmp.path, { { "char_002_amiya", item } });
    std::string client;
    OperatorCatalog catalog(tmp.path, [&] { return client; });
    struct Case {
        const char* client;
        const char* name;
        bool available;
    };
    for (const auto& c : std::array<Case, 6> { {
             { "Official", "阿米娅", true },
             { "Bilibili", "阿米娅", true },
             { "txwy", "阿米婭", false },
             { "YoStarEN", "Amiya", false },
             { "YoStarJP", "阿米娅", true },
             { "YoStarKR", "아미야", true },
         } }) {
        client = c.client;
        const auto snap = catalog.snapshot();
        CHECK(snap.at("client_type") == client);
        const auto& row = snap.at("operators").at(0);
        CHECK(row.at("name") == "阿米娅");
        CHECK(row.at("client_name") == c.name);
        CHECK(row.at("available_in_client") == c.available);
        CHECK(row.at("labels").size() == 5);
        CHECK(row.at("labels").at("ja-jp") == "阿米娅");
        CHECK(row.at("labels").at("en-us") == "Amiya");
    }
}

TEST_CASE("干员目录：缺失、损坏、恢复及无效目录降级")
{
    TempDir tmp;
    OperatorCatalog empty({ }, official);
    CHECK(empty.snapshot().at("available") == false);
    OperatorCatalog catalog(tmp.path, official);
    CHECK(catalog.snapshot().at("available") == false);
    for (auto text : { "{", "[]", R"({"chars":[]})", R"({"chars":{"char_x":{}}})" }) {
        write_text(tmp.path / "battle_data.json", text);
        const auto snap = catalog.snapshot();
        CHECK(snap.at("source") == "none");
        CHECK(snap.at("operators") == Json::array());
    }
    write_chars(tmp.path, { { "char_002_amiya", amiya() } });
    CHECK(catalog.snapshot().at("available") == true);
    const auto path = tmp.path / "battle_data.json";
    const auto old_time = std::filesystem::last_write_time(path);
    auto updated = amiya();
    updated["rarity"] = 6;
    write_chars(tmp.path, { { "char_002_amiya", updated } });
    std::filesystem::last_write_time(path, old_time + std::chrono::seconds(5));
    CHECK(catalog.snapshot().at("operators").at(0).at("rarity") == 6);
    std::filesystem::remove(path);
    CHECK(catalog.snapshot().at("available") == false);
}

TEST_CASE("干员头像：独立取图、文件变化、只允许目录收录的 ID")
{
    TempDir tmp;
    const std::string id = "char_002_amiya";
    const auto dir = tmp.path / "template/avatar";
    const auto file = dir / (id + ".png");
    constexpr std::string_view bytes = "\x89PNG\r\n\x1a\n"
                                       "abc";
    write_chars(tmp.path, { { id, amiya() } });
    write_text(file, bytes);
    write_text(dir / "char_unknown.png", bytes);
    OperatorCatalog catalog(tmp.path, official);
    REQUIRE(catalog.avatar(id).value() == bytes);
    CHECK_FALSE(catalog.avatar("char_unknown"));
    CHECK_FALSE(catalog.avatar("../char_002_amiya"));
    CHECK(catalog.snapshot().at("operators").at(0).at("has_avatar") == true);
    write_text(file, "invalid PNG");
    CHECK_FALSE(catalog.avatar(id));
    write_text(file, bytes);
    std::filesystem::resize_file(file, 4 * 1024 * 1024 + 1);
    CHECK_FALSE(catalog.avatar(id));
    std::filesystem::remove(file);
    std::filesystem::last_write_time(dir, std::filesystem::file_time_type::clock::now() + std::chrono::seconds(5));
    CHECK(catalog.snapshot().at("operators").at(0).at("has_avatar") == false);
    CHECK_FALSE(catalog.avatar(id));
    std::error_code ec;
    std::filesystem::create_symlink(dir / "char_unknown.png", file, ec);
    if (!ec) {
        CHECK_FALSE(catalog.avatar(id));
        std::filesystem::remove(file);
    }
    write_text(file, bytes);
    CHECK(catalog.snapshot().at("operators").at(0).at("has_avatar") == true);
    write_text(tmp.path / "battle_data.json", "{}");
    CHECK_FALSE(catalog.avatar(id));
}

TEST_CASE("干员目录：真实 core 资源" * doctest::test_suite("native"))
{
    OperatorCatalog catalog(maaweb::test::native_core_dir().value() / "resource", official);
    const auto snap = catalog.snapshot();
    REQUIRE(snap.at("available") == true);
    const auto& rows = snap.at("operators");
    const auto amiya_row = std::ranges::find_if(rows, [](const Json& row) {
        return row.at("id") == "char_002_amiya";
    });
    REQUIRE(amiya_row != rows.end());
    CHECK(amiya_row->at("name") == "阿米娅");
    CHECK(amiya_row->at("labels").at("en-us") == "Amiya");
    if (amiya_row->at("has_avatar") == true) {
        CHECK(catalog.avatar("char_002_amiya").has_value());
    }
}
