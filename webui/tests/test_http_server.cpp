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
    std::atomic<int> finished { 0 };
    std::mutex mutex;
    std::condition_variable cv;
    bool entered = false;

    HttpServerConfig config;
    config.shutdown = [&] {
        {
            std::lock_guard<std::mutex> lock(mutex);
            entered = true;
        }
        cv.notify_all();
        // 模拟回调内触发停机所需的一小段时间：若 worker 未 join，析构会先于回调结束返回
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
        ++finished;
    };

    int port = 0;
    auto server = start_server(std::move(config), port);
    REQUIRE(server != nullptr);
    auto res = post_shutdown(port);
    REQUIRE(res);
    REQUIRE(res->status == 202);

    {
        std::unique_lock<std::mutex> lock(mutex);
        REQUIRE(cv.wait_for(lock, std::chrono::seconds(2), [&] { return entered; }));
    }
    const auto begin = std::chrono::steady_clock::now();
    server.reset(); // ~HttpServer → stop() → join_shutdown_worker()
    const auto elapsed_ms
        = std::chrono::duration_cast<std::chrono::milliseconds>(
              std::chrono::steady_clock::now() - begin)
              .count();
    CHECK(elapsed_ms >= 100);
    CHECK(finished == 1);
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
