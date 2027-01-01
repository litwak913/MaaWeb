#include "http/http_server.h"

#include <doctest/doctest.h>
#include <httplib.h>
#include <nlohmann/json.hpp>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace {

using maaweb::webui::http::ApiReply;
using maaweb::webui::http::HttpServer;
using maaweb::webui::http::HttpServerConfig;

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

std::unique_ptr<HttpServer> start_server(HttpServerConfig config, int& port)
{
    for (int attempt = 0; attempt < 10; ++attempt) {
        port = free_loopback_port();
        if (port <= 0) {
            continue;
        }
        config.listen.host = "127.0.0.1";
        config.listen.port = port;
        auto server = std::make_unique<HttpServer>(config);
        if (server->start()) {
            return server;
        }
    }
    port = 0;
    return nullptr;
}

httplib::Result post_shutdown(int port)
{
    httplib::Client client { "127.0.0.1", port };
    client.set_connection_timeout(std::chrono::seconds(2));
    client.set_read_timeout(std::chrono::seconds(2));
    return client.Post("/api/shutdown", "", "application/json");
}

} // namespace

TEST_CASE("HTTP 路由透传钩子的状态码、响应体和 Content-Type")
{
    HttpServerConfig config;
    config.get_status = [] { return ApiReply { 503, R"({"error":"core_not_ready"})" }; };
    config.put_config = [](const std::string& body) {
        return ApiReply { 202, body, "application/octet-stream" };
    };

    int port = 0;
    auto server = start_server(std::move(config), port);
    REQUIRE(server != nullptr);
    httplib::Client client { "127.0.0.1", port };
    const auto status = client.Get("/api/status");
    REQUIRE(status);
    CHECK(status->status == 503);
    REQUIRE_FALSE(status->get_header_value("X-MaaWeb-Pid").empty());
    auto rejected = client.Post("/api/shutdown", httplib::Headers { { "X-MaaWeb-Expected-Pid", "0" } }, "", "application/json");
    REQUIRE(rejected);
    CHECK(rejected->status == 409);
    CHECK(status->body == R"({"error":"core_not_ready"})");
    CHECK(status->get_header_value("Content-Type") == "application/json");

    const std::string data("a\0b", 3);
    const auto result = client.Put("/api/config", data, "application/octet-stream");
    REQUIRE(result);
    CHECK(result->status == 202);
    CHECK(result->body == data);
    CHECK(result->get_header_value("Content-Type") == "application/octet-stream");
}

TEST_CASE("POST /api/shutdown 并发重复请求返回 202 且停机回调只执行一次")
{
    std::atomic<int> calls { 0 };
    std::mutex mutex;
    std::condition_variable cv;

    HttpServerConfig config;
    config.shutdown = [&] {
        {
            std::lock_guard<std::mutex> lock(mutex);
            ++calls;
        }
        cv.notify_all();
    };

    int port = 0;
    auto server = start_server(std::move(config), port);
    REQUIRE(server != nullptr);

    std::vector<std::thread> threads;
    std::atomic<int> ok_202 { 0 };
    for (int t = 0; t < 6; ++t) {
        threads.emplace_back([&] {
            for (int i = 0; i < 4; ++i) {
                if (auto res = post_shutdown(port)) {
                    if (res->status == 202
                        && nlohmann::json::parse(res->body).value("shutting_down", false)) {
                        ++ok_202;
                    }
                }
            }
        });
    }
    for (auto& t : threads) {
        t.join();
    }

    {
        std::unique_lock<std::mutex> lock(mutex);
        CHECK(cv.wait_for(lock, std::chrono::seconds(2), [&] { return calls.load() == 1; }));
    }
    server->stop(); // join 延时 worker 后再断言精确次数
    CHECK(ok_202 == 24);
    CHECK(calls == 1);
    server->stop(); // 重复 stop 幂等
    CHECK(calls == 1);
}

TEST_CASE("HttpServer 析构 join 在途停机回调，不在对象销毁后留下后台线程")
{
    std::mutex mutex;
    std::condition_variable cv;
    bool callback_entered = false;
    bool release_callback = false;
    bool callback_exited = false;
    bool destroy_returned = false;
    bool exited_before_destroy_returned = false;

    HttpServerConfig config;
    config.shutdown = [&] {
        {
            std::unique_lock<std::mutex> lock(mutex);
            callback_entered = true;
            cv.notify_all();
            (void)cv.wait_for(lock, std::chrono::seconds(5), [&] { return release_callback; });
            callback_exited = true;
        }
        cv.notify_all();
    };

    int port = 0;
    auto server = start_server(std::move(config), port);
    REQUIRE(server != nullptr);
    auto res = post_shutdown(port);
    REQUIRE(res);
    REQUIRE(res->status == 202);

    {
        std::unique_lock<std::mutex> lock(mutex);
        REQUIRE(cv.wait_for(lock, std::chrono::seconds(5), [&] { return callback_entered; }));
    }

    // 独立线程销毁对象：回调受控阻塞时析构必须先等待 join，不能提前返回。
    std::thread destroyer([&] {
        server.reset(); // ~HttpServer → stop() → join_shutdown_worker()
        {
            std::lock_guard<std::mutex> lock(mutex);
            exited_before_destroy_returned = callback_exited;
            destroy_returned = true;
        }
        cv.notify_all();
    });
    {
        std::unique_lock<std::mutex> lock(mutex);
        const bool returned_while_blocked = cv.wait_for(lock, std::chrono::milliseconds(100),
            [&] { return destroy_returned; });
        CHECK_FALSE(returned_while_blocked);
        release_callback = true;
        cv.notify_all();
    }
    destroyer.join();

    {
        std::lock_guard<std::mutex> lock(mutex);
        CHECK(callback_exited);
        CHECK(destroy_returned);
        CHECK(exited_before_destroy_returned);
    }
}

TEST_CASE("Copilot HTTP 路由传递请求体，超过 httplib 上限保留 JSON 413")
{
    HttpServerConfig config;
    config.upload_copilot = [](const std::string& body) { return ApiReply { 201, body }; };
    config.start_copilot = [](const std::string& body) { return ApiReply { 202, body }; };
    int port = 0;
    auto server = start_server(std::move(config), port);
    REQUIRE(server != nullptr);
    httplib::Client client { "127.0.0.1", port };
    const auto upload = client.Post("/api/copilot/upload", "{}", "application/json");
    REQUIRE(upload);
    CHECK(upload->status == 201);
    CHECK(upload->body == "{}");
    const auto start = client.Post("/api/copilot", "{}", "application/json");
    REQUIRE(start);
    CHECK(start->status == 202);
    CHECK(start->body == "{}");
    const auto large = client.Post("/api/copilot/upload", std::string(8 * 1024 * 1024 + 1, 'a'),
        "application/json");
    REQUIRE(large);
    CHECK(large->status == 413);
    CHECK(nlohmann::json::parse(large->body).at("error") == "copilot_too_large");
}

TEST_CASE("基建方案 HTTP 路由：列表、详情、导入命中钩子，未知 ID 与超限返回稳定错误码")
{
    HttpServerConfig config;
    config.get_resource_infrast_plans = [] {
        return ApiReply { 200, R"({"available":true,"resource_dir":true,"plans":[]})" };
    };
    config.get_resource_infrast_plan = [](const std::string& id) {
        if (id != "builtin/a.json") {
            return ApiReply { 404, R"({"error":"not_found"})" };
        }
        return ApiReply { 200, nlohmann::json { { "id", id } }.dump() };
    };
    config.post_resource_infrast_plan = [](const std::string& body) { return ApiReply { 201, body }; };

    int port = 0;
    auto server = start_server(std::move(config), port);
    REQUIRE(server != nullptr);
    httplib::Client client { "127.0.0.1", port };

    const auto list = client.Get("/api/resources/infrast-plans");
    REQUIRE(list);
    CHECK(list->status == 200);
    CHECK(nlohmann::json::parse(list->body).at("plans").is_array());

    const auto detail = client.Get("/api/resources/infrast-plans/builtin/a.json");
    REQUIRE(detail);
    CHECK(detail->status == 200);
    CHECK(nlohmann::json::parse(detail->body).at("id") == "builtin/a.json");
    // httplib 在路由匹配前解码百分号，编码后的 ID 与原样等价。
    const auto encoded = client.Get("/api/resources/infrast-plans/builtin%2Fa.json");
    REQUIRE(encoded);
    CHECK(encoded->status == 200);

    const auto missing = client.Get("/api/resources/infrast-plans/builtin/missing.json");
    REQUIRE(missing);
    CHECK(missing->status == 404);
    CHECK(nlohmann::json::parse(missing->body).at("error") == "not_found");
    // 未知来源与多段文件名不匹配详情路由，按未知 /api 路由返回 JSON 404。
    for (const auto* path : { "/api/resources/infrast-plans/other/a.json",
             "/api/resources/infrast-plans/builtin/a/b.json" }) {
        CAPTURE(path);
        const auto res = client.Get(path);
        REQUIRE(res);
        CHECK(res->status == 404);
        CHECK(nlohmann::json::parse(res->body).at("error") == "not_found");
    }

    const auto created = client.Post("/api/resources/infrast-plans", "{}", "application/json");
    REQUIRE(created);
    CHECK(created->status == 201);
    CHECK(created->body == "{}");

    const auto large = client.Post("/api/resources/infrast-plans",
        std::string(8 * 1024 * 1024 + 1, 'a'), "application/json");
    REQUIRE(large);
    CHECK(large->status == 413);
    CHECK(nlohmann::json::parse(large->body).at("error") == "infrast_plan_too_large");
}
