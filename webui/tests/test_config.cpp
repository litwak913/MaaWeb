// 磁盘用例一律走临时目录注入，不碰真实 config/。
#include "config/config_store.h"

#include "http/http_api.h"
#include "main/options.h"
#include "resources/stage_catalog.h"
#include "tasks/queue_control.h"
#include "test_util.h"

#include <doctest/doctest.h>
#include <nlohmann/json.hpp>

#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace {

namespace cfg = maaweb::webui::config;
namespace tasks = maaweb::webui::tasks;
using maaweb::test::make_doc;
using maaweb::test::read_text;
using maaweb::test::TempDir;
using maaweb::test::write_text;
using maaweb::webui::default_listen;
using maaweb::webui::ListenSpec;

bool is_hex32(const std::string& token)
{
    return token.size() == 32 && token.find_first_not_of("0123456789abcdef") == std::string::npos;
}

} // namespace

// ---- 首建与 token 生成 ----

TEST_CASE("首建：完整骨架 + token 无条件生成")
{
    TempDir tmp;
    const auto file = tmp.path / "config" / "maaweb.json"; // 父目录一并创建
    cfg::ConfigStore store { file };
    REQUIRE(store.load_and_init().ok);

    CHECK(std::filesystem::exists(file));
#ifndef _WIN32
    using std::filesystem::perms;
    CHECK(std::filesystem::status(file).permissions() == (perms::owner_read | perms::owner_write));
#endif
    const auto doc = store.document();
    CHECK(doc["version"] == 1);
    CHECK(is_hex32(doc["listen"]["token"].get<std::string>()));
    CHECK(doc["listen"]["host"] == "127.0.0.1");
    CHECK(doc["listen"]["port"] == 9527);
    CHECK(doc["game"]["client_type"] == "Official");
    CHECK(doc.at("third_party") == nlohmann::json { { "report_to_penguin", true }, { "penguin_id", "" }, { "report_to_yituliu", true }, { "yituliu_id", "" } });
    CHECK(doc["connection"]["touch_mode"] == "minitouch");
    CHECK(doc["connection"]["config"] == "General");
    CHECK(doc["connection"]["address_history"] == nlohmann::json::array());
    CHECK(doc["connection"]["retry_on_disconnected"] == true);
    CHECK(doc["connection"]["allow_adb_restart"] == true);
    CHECK(doc["connection"]["allow_adb_hard_restart"] == true);
    CHECK(doc["connection"]["kill_adb_on_exit"] == false);
    CHECK(doc["connection"]["adb_lite"] == false);
    CHECK_FALSE(doc["connection"].contains("client_type"));
    CHECK(doc["task_queue"].is_array());
    CHECK(doc["gui"].is_object());
}

TEST_CASE("connection：新字段可选，校验类型与历史上限，允许未知字段")
{
    auto doc = make_doc("127.0.0.1", 9527, "token");
    auto& conn = doc["connection"];
    conn = { { "future", 1 }, { "config", "Custom" }, { "address_history", { "1", "2", "3", "4", "5" } } };
    CHECK(cfg::validate_config_fields(doc).ok);
    conn["address_history"].push_back("6");
    CHECK_FALSE(cfg::validate_config_fields(doc).ok);
    conn["address_history"] = { 1 };
    CHECK_FALSE(cfg::validate_config_fields(doc).ok);
    conn = { { "adb_lite", "true" } };
    CHECK_FALSE(cfg::validate_config_fields(doc).ok);
    conn = { { "config", false } };
    CHECK_FALSE(cfg::validate_config_fields(doc).ok);
}

TEST_CASE("third_party：旧配置不迁移，回写只改空 ID，整份 PUT 仍可覆盖")
{
    TempDir tmp;
    const auto file = tmp.path / "maaweb.json";
    auto doc = make_doc("127.0.0.1", 9527, "token");
    doc["connection"]["client_type"] = "txwy";
    doc["future"] = 7;
    write_text(file, doc.dump());
    cfg::ConfigStore store(file);
    REQUIRE(store.load_and_init().ok);
    CHECK(store.is_txwy());
    CHECK(store.document() == doc);
    CHECK(cfg::doc_third_party_penguin_id(doc).empty());
    CHECK(cfg::doc_third_party_bool(doc, "report_to_penguin", true));
    CHECK_FALSE(store.update_third_party_id_if_empty("future", "bad"));
    CHECK_FALSE(store.update_third_party_id_if_empty("penguin_id", " "));
    REQUIRE(store.update_third_party_id_if_empty("penguin_id", "first"));
    CHECK_FALSE(store.update_third_party_id_if_empty("penguin_id", "other"));
    CHECK(nlohmann::json::parse(read_text(file.string() + ".bak")) == doc);
    doc["third_party"]["penguin_id"] = "first";
    CHECK(store.document() == doc);
    CHECK(nlohmann::json::parse(read_text(file)) == doc);

    doc["game"]["client_type"] = "Official";
    doc["third_party"] = { { "report_to_penguin", false }, { "future", 9 }, { "penguin_id", "" } };
    REQUIRE(tasks::ConfigUpdate(doc).apply(store).ok);
    CHECK_FALSE(store.is_txwy());
    CHECK_FALSE(cfg::doc_third_party_bool(store.document(), "report_to_penguin", true));
    bool first = false, second = false;
    std::jthread a([&] { first = store.update_third_party_id_if_empty("penguin_id", "a"); });
    std::jthread b([&] { second = store.update_third_party_id_if_empty("penguin_id", "b"); });
    REQUIRE(store.apply_task_queue(nlohmann::json::array()).ok);
    a.join();
    b.join();
    CHECK(first != second);
    doc["third_party"]["penguin_id"] = first ? "a" : "b";
    doc["task_queue"] = nlohmann::json::array();
    CHECK(store.document() == doc);
    CHECK(nlohmann::json::parse(read_text(file)) == doc);
}

TEST_CASE("third_party：PUT 拒绝类型错误，启动保留旧文件中的非法块且不回写")
{
    TempDir tmp;
    const auto file = tmp.path / "maaweb.json";
    auto doc = make_doc("127.0.0.1", 9527, "token");
    for (const auto& invalid : nlohmann::json::array({ nullptr, false, 42, "text",
             { { "report_to_penguin", 1 } }, { { "report_to_yituliu", "true" } },
             { { "penguin_id", nullptr } }, { { "yituliu_id", false } } })) {
        doc["third_party"] = invalid;
        write_text(file, doc.dump());
        cfg::ConfigStore store(file);
        REQUIRE(store.load_and_init().ok);
        const auto result = tasks::ConfigUpdate(doc).apply(store);
        CHECK(result.status == 400);
        CHECK(result.code == "config_third_party_invalid");
        CHECK_FALSE(store.update_third_party_id_if_empty("penguin_id", "value"));
        CHECK(store.document() == doc);
        CHECK(nlohmann::json::parse(read_text(file)) == doc);
    }
}

TEST_CASE("doc_client_type：game.client_type 单一来源，旧 connection.client_type 仅回退，默认 Official")
{
    CHECK(cfg::is_valid_client_type("Official"));
    CHECK(cfg::is_valid_client_type("YoStarEN"));
    CHECK_FALSE(cfg::is_valid_client_type(""));
    CHECK_FALSE(cfg::is_valid_client_type("CN"));
    CHECK(cfg::doc_client_type(nlohmann::json::object()) == "Official");
    CHECK(cfg::doc_client_type(nlohmann::json {
              { "connection", { { "client_type", "YoStarJP" } } } })
        == "YoStarJP");
    CHECK(cfg::doc_client_type(nlohmann::json {
              { "game", { { "client_type", "txwy" } } },
              { "connection", { { "client_type", "YoStarJP" } } } })
        == "txwy");
    CHECK(cfg::doc_client_type(nlohmann::json {
              { "game", { { "client_type", "Nope" } } },
              { "connection", { { "client_type", "YoStarKR" } } } })
        == "YoStarKR");
    CHECK(cfg::doc_client_type(nlohmann::json {
              { "game", { { "client_type", "  Bilibili  " } } } })
        == "Bilibili");
}

TEST_CASE("listen.token 缺失 → 生成补写且 .bak 滚动")
{
    TempDir tmp;
    const auto file = tmp.path / "maaweb.json";
    write_text(file, R"({"version":1,"listen":{"host":"0.0.0.0","port":9000}})");

    cfg::ConfigStore store { file };
    REQUIRE(store.load_and_init().ok);

    const std::string token = store.document()["listen"]["token"];
    CHECK(is_hex32(token));
    // 磁盘已同步（GET 与磁盘一致）
    const auto disk = nlohmann::json::parse(read_text(file));
    CHECK(disk["listen"]["token"] == token);
    // .bak = 补写前的原文（主文件存在时先滚动）
    const auto bak = nlohmann::json::parse(read_text(file.string() + ".bak"));
    CHECK(bak["listen"]["host"] == "0.0.0.0");
    CHECK_FALSE(bak["listen"].contains("token"));
}

// ---- version 拒启（不识别即拒绝，不做静默猜测）----

TEST_CASE("version 缺失/非整数/不识别 → 拒启")
{
    const std::vector<std::string> bad_files = {
        R"({"version":2,"listen":{"host":"127.0.0.1","port":9527,"token":"x"}})",
        R"({"listen":{"host":"127.0.0.1","port":9527,"token":"x"}})",
        R"({"version":"1","listen":{"host":"127.0.0.1","port":9527,"token":"x"}})",
    };
    for (const auto& content : bad_files) {
        TempDir tmp;
        const auto file = tmp.path / "maaweb.json";
        write_text(file, content);
        cfg::ConfigStore store { file };
        const auto init = store.load_and_init();
        CHECK_FALSE(init.ok);
        CHECK_FALSE(init.error.empty());
    }
}

TEST_CASE("listen 显式非 object → 结构化拒启不崩溃；缺失/null → 补默认 listen 骨架")
{
    for (const char* content : {
             R"({"version":1,"listen":123})",
             R"({"version":1,"listen":"abc"})",
             R"({"version":1,"listen":[1]})",
         }) {
        TempDir tmp;
        const auto file = tmp.path / "maaweb.json";
        write_text(file, content);
        cfg::ConfigStore store { file };
        const auto init = store.load_and_init();
        CHECK_FALSE(init.ok);
        CHECK_FALSE(init.error.empty());
    }

    // 主文件损坏且 .bak 的 listen 为非 object → 不采纳坏 .bak，同样拒启
    {
        TempDir tmp;
        const auto file = tmp.path / "maaweb.json";
        write_text(file, "{ corrupted");
        write_text(file.string() + ".bak", R"({"version":1,"listen":true})");
        cfg::ConfigStore store { file };
        CHECK_FALSE(store.load_and_init().ok);
    }

    // listen 缺失或为 null → 补默认 host/port + 生成 token 落盘，不写残缺对象
    for (const char* content : { R"({"version":1})", R"({"version":1,"listen":null})" }) {
        TempDir tmp;
        const auto file = tmp.path / "maaweb.json";
        write_text(file, content);
        cfg::ConfigStore store { file };
        REQUIRE(store.load_and_init().ok);
        const auto doc = store.document();
        CHECK(doc["listen"].is_object());
        const auto defaults = default_listen();
        CHECK(doc["listen"]["host"] == defaults.host);
        CHECK(doc["listen"]["port"] == defaults.port);
        CHECK(is_hex32(doc["listen"]["token"].get<std::string>()));

        const auto disk = nlohmann::json::parse(read_text(file));
        CHECK(disk["listen"] == doc["listen"]);
    }
}

TEST_CASE("version 不识别时不采纳 .bak（静默猜测比拒绝更危险）")
{
    TempDir tmp;
    const auto file = tmp.path / "maaweb.json";
    // version=2 主文件 + version=1 备份：拒启，不静默从 .bak 恢复
    write_text(tmp.path / "maaweb.json.bak", make_doc("1.2.3.4", 1, "bak").dump());
    write_text(file, R"({"version":2,"listen":{"host":"0.0.0.0","port":2}})");

    cfg::ConfigStore store { file };
    CHECK_FALSE(store.load_and_init().ok);
}

// ---- 损坏恢复 ----

TEST_CASE("主文件损坏 → .bak 采纳回写；token 保留不重生成")
{
    TempDir tmp;
    const auto file = tmp.path / "maaweb.json";
    write_text(tmp.path / "maaweb.json.bak", make_doc("10.0.0.9", 9000, "keepme").dump());
    write_text(file, "{ corrupted !!");

    cfg::ConfigStore store { file };
    REQUIRE(store.load_and_init().ok);
    CHECK(store.document()["listen"]["host"] == "10.0.0.9");
    CHECK(store.document()["listen"]["token"] == "keepme"); // .bak 的 token 原样保留

    // 回写后主文件可解析且与采纳内容一致
    const auto disk = nlohmann::json::parse(read_text(file));
    CHECK(disk["listen"]["host"] == "10.0.0.9");
    CHECK(disk["listen"]["token"] == "keepme");
}

TEST_CASE("主文件损坏且无备份 / 备份同坏 → 拒启")
{
    {
        TempDir tmp;
        const auto file = tmp.path / "maaweb.json";
        write_text(file, "bad main");
        cfg::ConfigStore store { file };
        CHECK_FALSE(store.load_and_init().ok);
    }
    {
        TempDir tmp;
        const auto file = tmp.path / "maaweb.json";
        write_text(file, "bad main");
        write_text(tmp.path / "maaweb.json.bak", "bad bak");
        cfg::ConfigStore store { file };
        CHECK_FALSE(store.load_and_init().ok);
    }
}

// ---- PUT：整份替换 / 透传 / 校验 ----

TEST_CASE("PUT 整份替换：未知字段透传且重启仍在")
{
    TempDir tmp;
    const auto file = tmp.path / "maaweb.json";
    cfg::ConfigStore store { file };
    REQUIRE(store.load_and_init().ok);

    nlohmann::json body = store.document();
    body["future_field"] = nlohmann::json { { "nested", 7 } }; // 未知顶层字段
    body["listen"]["port"] = 9528;
    body["task_queue"] = nlohmann::json::parse(R"([
        {"type":"Fight","name":"  Test  "},
        {"type":"NoSuchTaskType","enabled":false,"params":{"x":1},"name":"  Raw  "}
    ])");
    const tasks::ConfigUpdate update(body);
    REQUIRE(update.validation().ok);
    CHECK(update.queue().at(0).at("name") == "Test");
    CHECK(update.queue().at(1) == body.at("task_queue").at(1));
    REQUIRE(update.apply(store).ok);
    CHECK(store.document() == update.document());
    CHECK(store.document()["listen"]["port"] == 9528);
    CHECK(store.document()["future_field"]["nested"] == 7);

    // "重启仍生效"：新 store 从磁盘重读
    cfg::ConfigStore reloaded { file };
    REQUIRE(reloaded.load_and_init().ok);
    CHECK(reloaded.document() == update.document());
    CHECK(reloaded.document()["listen"]["port"] == 9528);
    CHECK(reloaded.document()["future_field"]["nested"] == 7);
}

TEST_CASE("PUT 校验拒绝：400 且内存不变")
{
    TempDir tmp;
    const auto file = tmp.path / "maaweb.json";
    cfg::ConfigStore store { file };
    REQUIRE(store.load_and_init().ok);
    const auto before = store.document();

    struct BadCase {
        nlohmann::json body;
        const char* code;
    };
    const std::vector<BadCase> bad_cases = {
        { nlohmann::json::array({ 1, 2 }), "config_not_object" }, // 非 object
        { nlohmann::json { { "listen", nlohmann::json { { "host", "h" }, { "port", 9527 } } } },
            "config_version_invalid" }, // 缺 version
        { nlohmann::json { { "version", 2 },
              { "listen", nlohmann::json { { "host", "h" }, { "port", 9527 } } } },
            "config_version_unsupported" }, // version 不识别
        { nlohmann::json { { "version", 1 } }, "config_listen_missing" }, // 缺 listen
        { nlohmann::json { { "version", 1 },
              { "listen", { { "host", "" }, { "port", 9527 } } } },
            "config_listen_invalid" }, // host 空
        { nlohmann::json { { "version", 1 },
              { "listen", { { "host", "h" }, { "port", 0 } } } },
            "config_listen_invalid" }, // port 越界
        { nlohmann::json { { "version", 1 },
              { "listen", { { "host", "h" }, { "port", 70000 } } } },
            "config_listen_invalid" },
        { nlohmann::json { { "version", 1 },
              { "listen", { { "host", "h" }, { "port", 9527 }, { "token", 5 } } } },
            "config_token_invalid" }, // token 非串
        { nlohmann::json { { "version", 1 },
              { "listen", { { "host", "h" }, { "port", 9527 } } },
              { "game", nlohmann::json::array() } },
            "config_game_invalid" }, // game 非对象
        { nlohmann::json { { "version", 1 },
              { "listen", { { "host", "h" }, { "port", 9527 } } },
              { "game", { { "client_type", "Nope" } } } },
            "config_client_type_invalid" }, // 客户端类型非法
    };
    for (const auto& bad : bad_cases) {
        const auto result = tasks::ConfigUpdate(bad.body).apply(store);
        CHECK_FALSE(result.ok);
        CHECK(result.status == 400);
        CHECK(result.code == bad.code);
        CHECK(result.params.is_object());
        CHECK_FALSE(result.error.empty());
        if (std::string_view(bad.code) == "config_version_invalid") {
            CHECK(result.params.at("supported") == cfg::kSchemaVersion);
        }
        if (std::string_view(bad.code) == "config_version_unsupported") {
            CHECK(result.params.at("version") == 2);
            CHECK(result.params.at("supported") == cfg::kSchemaVersion);
        }
    }
    CHECK(store.document() == before); // 校验失败不落内存
}

TEST_CASE("ConfigUpdate：基础字段和队列按顺序校验，直接提交也不能跳过校验")
{
    TempDir tmp;
    const auto file = tmp.path / "maaweb.json";
    cfg::ConfigStore store { file };
    REQUIRE(store.load_and_init().ok);
    const auto before = store.document();

    auto missing_queue = before;
    missing_queue.erase("task_queue");
    const tasks::ConfigUpdate missing(missing_queue);
    REQUIRE(missing.validation().ok);
    CHECK(missing.queue() == nlohmann::json::array());
    CHECK(missing.document() == missing_queue);

    nlohmann::json non_array_queue = before;
    non_array_queue["task_queue"] = nlohmann::json::object();
    nlohmann::json null_queue = before;
    null_queue["task_queue"] = nullptr;

    nlohmann::json bad_entry_queue = before;
    bad_entry_queue["task_queue"] = nlohmann::json::array(
        { nlohmann::json { { "type", "Fight" }, { "params", "bad" } } });

    nlohmann::json bad_game = before;
    bad_game["game"] = nlohmann::json::array();

    struct BadCase {
        nlohmann::json body;
        const char* code;
    };
    const std::vector<BadCase> bad_cases = {
        { nlohmann::json::array({ 1 }), "config_not_object" },
        { nlohmann::json { { "version", 99 } }, "config_version_unsupported" },
        { nlohmann::json { { "version", 1 } }, "config_listen_missing" },
        { nlohmann::json { { "version", 1 },
              { "listen", { { "host", "h" }, { "port", 99999 } } } },
            "config_listen_invalid" },
        { non_array_queue, "invalid_task_queue" },
        { null_queue, "invalid_task_queue" },
        { bad_entry_queue, "invalid_task_entry" },
        { bad_game, "config_game_invalid" },
    };
    for (const auto& bad : bad_cases) {
        const tasks::ConfigUpdate update(bad.body);
        const auto& checked = update.validation();
        CHECK_FALSE(checked.ok);
        CHECK(checked.status == 400);
        CHECK(checked.code == bad.code);
        CHECK(checked.params.is_object());

        const auto applied = update.apply(store);
        CHECK_FALSE(applied.ok);
        CHECK(applied.status == checked.status);
        CHECK(applied.code == checked.code);
        CHECK(applied.params == checked.params);
        CHECK(store.document() == before);
    }

    CHECK_FALSE(std::filesystem::exists(file.string() + ".bak"));
    CHECK(nlohmann::json::parse(read_text(file)) == before);
    const auto entry_err = tasks::ConfigUpdate(bad_entry_queue).validation();
    CHECK(entry_err.params.at("index") == 0);
    CHECK(entry_err.params.at("field") == "params");
    CHECK(entry_err.params.at("reason") == "invalid_params_type");

    // 多个错误并存时按固定顺序返回首个错误码
    auto multi = bad_entry_queue;
    multi["third_party"] = false;
    multi["connection"] = false;
    multi["game"] = false;
    multi["listen"]["token"] = false;
    multi["listen"]["port"] = 0;
    multi["gui"] = false;
    multi["version"] = 2;
    CHECK(tasks::ConfigUpdate(multi).validation().code == "config_version_unsupported");
    multi["version"] = 1;
    CHECK(tasks::ConfigUpdate(multi).validation().code == "config_gui_invalid");
    multi.erase("gui");
    CHECK(tasks::ConfigUpdate(multi).validation().code == "config_listen_invalid");
    multi["listen"]["port"] = 9527;
    CHECK(tasks::ConfigUpdate(multi).validation().code == "config_token_invalid");
    multi["listen"].erase("token");
    CHECK(tasks::ConfigUpdate(multi).validation().code == "config_game_invalid");
    multi.erase("game");
    CHECK(tasks::ConfigUpdate(multi).validation().code == "config_connection_invalid");
    multi.erase("connection");
    CHECK(tasks::ConfigUpdate(multi).validation().code == "config_third_party_invalid");
    multi.erase("third_party");
    CHECK(tasks::ConfigUpdate(multi).validation().code == "invalid_task_entry");
}

TEST_CASE(".bak 每次落盘前滚动")
{
    TempDir tmp;
    const auto file = tmp.path / "maaweb.json";
    cfg::ConfigStore store { file };
    REQUIRE(store.load_and_init().ok);
    const auto first = store.document();

    nlohmann::json second = first;
    second["listen"]["port"] = 9530;
    REQUIRE(tasks::ConfigUpdate(second).apply(store).ok);

    // .bak 即上一版文档
    const auto bak = nlohmann::json::parse(read_text(file.string() + ".bak"));
    CHECK(bak == first);
}

TEST_CASE("写盘失败：启动不拒启、PUT 500 且内存不变")
{
    TempDir tmp;
    // 占位普通文件作父路径 → 目录创建必然失败（写盘故障注入）
    const auto blocker = tmp.path / "blocker";
    write_text(blocker, "x");
    const auto file = tmp.path / "blocker" / "maaweb.json";

    cfg::ConfigStore store { file };
    REQUIRE(store.load_and_init().ok); // 写失败不拒启
    const auto before = store.document();
    CHECK(is_hex32(before["listen"]["token"].get<std::string>())); // token 留内存

    const auto applied = tasks::ConfigUpdate(before).apply(store);
    CHECK_FALSE(applied.ok);
    CHECK(applied.status == 500);
    CHECK(applied.code == "config_write_failed");
    CHECK(applied.params.empty());
    CHECK_FALSE(applied.error.empty());
    CHECK_FALSE(store.update_third_party_id_if_empty("penguin_id", "value"));
    CHECK(store.document() == before); // 内存不接受未落盘的修改
}

// ---- 三层优先级与重启提示 ----

TEST_CASE("三层优先级：CLI > 配置文件 > 内置默认")
{
    const auto conf = make_doc("10.0.0.5", 7777, "cfg-token");
    const ListenSpec cli { "1.1.1.1", 80 };

    CHECK(cfg::resolve_listen(std::nullopt, conf) == (ListenSpec { "10.0.0.5", 7777 }));
    CHECK(cfg::resolve_listen(cli, conf) == cli);
    CHECK(cfg::resolve_listen(std::nullopt, nlohmann::json::object()) == default_listen());
    // 无效字段（port 越界）回默认
    CHECK(cfg::resolve_listen(std::nullopt,
              nlohmann::json { { "listen", { { "host", "h" }, { "port", 0 } } } })
        == default_listen());

    CHECK(cfg::resolve_token("", conf) == "cfg-token");
    CHECK(cfg::resolve_token("cli", conf) == "cli");
    CHECK(cfg::resolve_token("", nlohmann::json::object()).empty());
}

TEST_CASE("PUT /api/config：连续保存以启动端口为准，改回后清除重启提示")
{
    namespace webui = maaweb::webui;
    TempDir tmp;
    cfg::ConfigStore store { tmp.path / "maaweb.json" };
    REQUIRE(store.load_and_init().ok);
    std::mutex mutex;
    std::unique_ptr<webui::core::MaaCoreAdapter> adapter;
    webui::tasks::TaskRunTracker tracker;
    webui::tasks::StartCoordinator coordinator(store, adapter, tracker, mutex);
    const std::function<void()> shutdown;
    webui::resources::StageCatalog stages({ }, [&] { return cfg::doc_client_type(store.document()); },
        [] { return 0; });
    webui::http::HttpServerConfig api;
    const auto initial = store.document();
    api.listen = cfg::resolve_listen(std::nullopt, initial);
    api.token = cfg::doc_token(initial);
    webui::http::bind_config_api(api,
        { mutex, store, adapter, tracker, coordinator, shutdown, stages, tmp.path }, { });

    const auto save_port = [&](int port) {
        auto doc = store.document();
        doc["listen"]["port"] = port;
        const auto reply = api.put_config(doc.dump());
        REQUIRE(reply.status == 200);
        const auto body = nlohmann::json::parse(reply.body);
        CHECK_FALSE(body.contains("warning"));
        return body.at("restart_required").get<bool>();
    };
    CHECK(save_port(9528));
    CHECK(save_port(9528));
    CHECK_FALSE(save_port(9527));
}

TEST_CASE("restart_hint：地址或 token 与启动值不同，重复保存仍需重启")
{
    const cfg::RestartBaseline running { default_listen(), "aaa" };
    const auto initial = make_doc("127.0.0.1", 9527, "aaa");
    auto missing_token = initial;
    missing_token["listen"].erase("token");
    for (const auto& changed : { make_doc("0.0.0.0", 9527, "aaa"),
             make_doc("127.0.0.1", 9527, "bbb"), make_doc("127.0.0.1", 9527, ""), missing_token }) {
        CAPTURE(changed);
        CHECK(cfg::restart_hint(running, initial, changed).restart_required);
        CHECK(cfg::restart_hint(running, changed, changed).restart_required);
        CHECK_FALSE(cfg::restart_hint(running, changed, initial).restart_required);
    }
}

TEST_CASE("restart_hint：CLI 覆盖只警告本次修改，未覆盖的字段仍与启动值比较")
{
    const auto before = make_doc("127.0.0.1", 9527, "aaa");
    const auto after = make_doc("0.0.0.0", 80, "bbb");

    const cfg::RestartBaseline listen_cli { { "9.9.9.9", 1 }, "aaa", true, false };
    const auto hint = cfg::restart_hint(listen_cli, before, after);
    CHECK(hint.restart_required);
    CHECK(hint.warning.find("--listen") != std::string::npos);
    const auto repeated = cfg::restart_hint(listen_cli, after, after);
    CHECK(repeated.restart_required);
    CHECK(repeated.warning.empty());

    const cfg::RestartBaseline token_cli { default_listen(), "cli-token", false, true };
    const auto cleared = cfg::restart_hint(token_cli, before, make_doc("127.0.0.1", 9527, ""));
    CHECK_FALSE(cleared.restart_required);
    CHECK(cleared.warning.find("--token") != std::string::npos);
    CHECK(cfg::restart_hint(token_cli, after, after).restart_required);

    const cfg::RestartBaseline both_cli { { "9.9.9.9", 1 }, "cli-token", true, true };
    const auto both = cfg::restart_hint(both_cli, before, after);
    CHECK_FALSE(both.restart_required);
    CHECK(both.warning.find("--listen") != std::string::npos);
    CHECK(both.warning.find("--token") != std::string::npos);

    const auto untouched = cfg::restart_hint(both_cli, after, after);
    CHECK_FALSE(untouched.restart_required);
    CHECK(untouched.warning.empty());
}

TEST_CASE("gui.close_to_tray 只接受布尔值并允许未知字段")
{
    auto doc = make_doc("127.0.0.1", 9527, "");
    doc["gui"] = { { "future", 3 }, { "close_to_tray", false } };
    CHECK(cfg::validate_config_fields(doc).ok);
    doc["gui"]["close_to_tray"] = "true";
    CHECK_FALSE(cfg::validate_config_fields(doc).ok);
    doc["gui"] = nullptr;
    CHECK_FALSE(cfg::validate_config_fields(doc).ok);
}
