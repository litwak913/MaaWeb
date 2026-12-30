#include "copilot/copilot_store.h"
#include "test_util.h"

namespace {
namespace fs = std::filesystem;
namespace copilot = maaweb::webui::copilot;
using maaweb::test::TempDir;
using maaweb::test::write_text;
using Json = nlohmann::json;
constexpr auto normal = R"({"stage_name":"main_01-07","actions":[],"unknown":{"keep":1}})";
constexpr auto sss = R"({"type":"SSS","stage_name":"保全","tool_men":{},"stages":[
    {"stage_name":"lt_01_01","draw_as_possible":true,"strategies":[{"tool_men":{},"location":[0,1]}]}]})";
}

TEST_CASE("Copilot 同名作业独立保存，按字段识别类型并保留扩展字段")
{
    TempDir dir;
    const auto first = copilot::upload(dir.path, "作业.json", normal);
    const auto second = copilot::upload(dir.path, "作业.json", R"({"stage_name":"mem_12fce_1","actions":[]})");
    REQUIRE(first.ok());
    REQUIRE(second.ok());
    CHECK(first.job.path != second.job.path);
    CHECK(first.job.path.parent_path() == dir.path / "copilot");
    CHECK(first.job.task_type == "Copilot");
    CHECK(second.job.task_type == "ParadoxCopilot");
    CHECK(Json::parse(maaweb::test::read_text(first.job.path)) == Json::parse(normal));
    const auto name = first.job.path.filename().string();
    const auto loaded = copilot::load(dir.path, name);
    REQUIRE(loaded.ok());
    CHECK(loaded.job.path == first.job.path);
    CHECK(loaded.job.stage_name == "main_01-07");
    write_text(first.job.path, "{}");
    CHECK(copilot::load(dir.path, name).error == "invalid_copilot_content");
    CHECK(copilot::load(dir.path, second.job.path.filename().string()).ok());

    const auto third = copilot::upload(dir.path, "sss.JSON", sss);
    REQUIRE(third.ok());
    CHECK(third.job.task_type == "SSSCopilot");
    const auto saved = Json::parse(maaweb::test::read_text(third.job.path));
    CHECK(saved.at("stages").at(0).at("actions") == Json::array());
    const auto sss_name = third.job.path.filename().string();
    CHECK(copilot::load(dir.path, sss_name).ok());
    // 落盘后被外部改写时，core 将直接读取该文件，不能只在内存中补字段。
    write_text(third.job.path, sss);
    CHECK(copilot::load(dir.path, sss_name).field == "/stages/0/actions");
    CHECK(std::distance(fs::directory_iterator(dir.path / "copilot"), fs::directory_iterator()) == 3);
}

TEST_CASE("Copilot 文件名、路径隔离、大小限制及读写错误")
{
    TempDir dir;
    for (const auto* name : { "", ".json", "../x.json", "C:\\x.json", "/x.json", "a/b.json", "x.txt", "a\nb.json" }) {
        CAPTURE(name);
        CHECK(copilot::upload(dir.path, name, normal).error == "invalid_copilot_filename");
        CHECK(copilot::load(dir.path, name).error == "invalid_copilot_filename");
    }
    CHECK(copilot::load(dir.path, "paste.json").error == "invalid_copilot_filename");
    const std::string name = std::string(32, 'a') + ".json";
    CHECK(copilot::load(dir.path, name).error == "copilot_not_found");

    SUBCASE("上限包含边界，落盘后也重新检查大小")
    {
        std::string content = normal;
        content.resize(copilot::kMaxBytes, ' ');
        REQUIRE(copilot::upload(dir.path, "a.json", content).ok());
        content.push_back(' ');
        CHECK(copilot::upload(dir.path, "a.json", content).error == "copilot_too_large");
        write_text(dir.path / "copilot" / name, content);
        CHECK(copilot::load(dir.path, name).error == "copilot_too_large");
    }
    SUBCASE("目录不可创建")
    {
        write_text(dir.path / "copilot", "blocked");
        CHECK(copilot::upload(dir.path, "a.json", normal).error == "copilot_write_failed");
    }
    SUBCASE("目录不能当作业")
    {
        fs::create_directories(dir.path / "copilot" / name);
        CHECK(copilot::load(dir.path, name).error == "copilot_read_failed");
    }
#ifndef _WIN32
    SUBCASE("不跟随文件符号链接")
    {
        write_text(dir.path / "external", normal);
        fs::create_directory(dir.path / "copilot");
        fs::create_symlink(dir.path / "external", dir.path / "copilot" / name);
        CHECK(copilot::load(dir.path, name).error == "copilot_read_failed");
    }
    SUBCASE("不跟随作业目录符号链接")
    {
        write_text(dir.path / "external" / name, normal);
        fs::create_directory_symlink(dir.path / "external", dir.path / "copilot");
        CHECK(copilot::load(dir.path, name).error == "copilot_read_failed");
        CHECK(copilot::upload(dir.path, "a.json", normal).error == "copilot_write_failed");
    }
#endif
}

TEST_CASE("Copilot 拒绝畸形作业并定位字段，校验失败不落盘")
{
    TempDir dir;
    auto reject = [&](const std::string& text, const char* field) {
        CAPTURE(text);
        const auto result = copilot::upload(dir.path, "a.json", text);
        CHECK(result.error == "invalid_copilot_content");
        CHECK(result.field == field);
        CHECK_FALSE(result.reason.empty());
    };
    reject("bad", "");
    reject(std::string(normal) + char(0) + "extra", "");
    reject("[]", "");
    reject(std::string(80, '[') + std::string(80, ']'), "");
    reject(R"({"stage_name":" "})", "/stage_name");
    reject(R"({"stage_name":"x"})", "/actions");
    reject(R"({"stage_name":"x","groups":[{"name":"group","opers":[{}]}]})", "/groups/0/opers/0/name");
    reject(R"({"stage_name":"x","actions":[null]})", "/actions/0");
    reject(R"({"stage_name":"x","actions":[{"type":"移动镜头","distance":[1]}]})", "/actions/0/distance");
    reject(R"({"stage_name":"x","actions":[{"type":"SetUnitLocation","name":"x","location":[1.5,2]}]})", "/actions/0/location");
    reject(R"({"stage_name":"x","actions":[{"type":"Swipe","begin":[1,2]}]})", "/actions/0/begin");
    reject(R"({"stage_name":"x","type":"SSS","tool_men":{},"stages":[]})", "/stages");
    auto job = Json::parse(sss);
    job["stages"][0]["strategies"][0]["location"] = { 1 };
    reject(job.dump(), "/stages/0/strategies/0/location");
    job["stages"][0].erase("draw_as_possible");
    reject(job.dump(), "/stages/0/draw_as_possible");
    CHECK_FALSE(fs::exists(dir.path / "copilot"));
}
