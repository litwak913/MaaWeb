#include "loopback_server.h"
#include "main/version.h"
#include "net/http_client.h"

#include <doctest/doctest.h>
#include <spdlog/sinks/ostream_sink.h>
#include <spdlog/spdlog.h>

#include <atomic>
#include <chrono>
#include <future>
#include <memory>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace {

using maaweb::test::LoopbackServer;
using maaweb::webui::net::CurlHttpClient;
using maaweb::webui::net::HttpError;
using maaweb::webui::net::HttpRequest;
using maaweb::webui::net::HttpResponse;

HttpRequest local_request(const LoopbackServer& server, const std::string& path = "/")
{
    HttpRequest request;
    request.url = "http://127.0.0.1:" + std::to_string(server.port) + path;
    request.method = "GET";
    request.use_environment_proxy = false;
    request.total_timeout_ms = 2000;
    return request;
}

std::vector<std::string> values(const HttpResponse& response, const std::string& key)
{
    std::vector<std::string> result;
    for (const auto& [name, value] : response.headers) {
        if (name == key)
            result.push_back(value);
    }
    return result;
}

struct CaptureLog {
    std::ostringstream output;
    std::shared_ptr<spdlog::logger> previous = spdlog::default_logger();

    CaptureLog()
    {
        auto sink = std::make_shared<spdlog::sinks::ostream_sink_mt>(output);
        auto logger = std::make_shared<spdlog::logger>("test-http", sink);
        logger->set_level(spdlog::level::debug);
        spdlog::set_default_logger(std::move(logger));
    }

    ~CaptureLog() { spdlog::set_default_logger(previous); }
};

} // namespace

TEST_CASE("HttpClient：方法、二进制体、默认及显式 UA、请求头透传")
{
    LoopbackServer server;
    auto echo = [](const httplib::Request& req, httplib::Response& res) {
        res.set_header("X-Method", req.method);
        res.set_header("X-UA", req.get_header_value("User-Agent"));
        res.set_header("X-UA-Count", std::to_string(req.get_header_value_count("User-Agent")));
        res.set_header("X-Type", req.get_header_value("Content-Type"));
        res.set_header("X-Key", req.get_header_value("X-Penguin-Idempotency-Key"));
        res.set_content(req.body, "application/octet-stream");
    };
    server.server.Get("/", echo);
    server.server.Post("/", echo);
    server.server.Put("/", echo);
    server.server.Patch("/", echo);
    server.server.Delete("/", echo);
    server.start();

    CurlHttpClient client;
    for (const std::string method : { "GET", "HEAD", "POST", "PUT", "PATCH", "DELETE" }) {
        CAPTURE(method);
        auto req = local_request(server);
        req.method = method;
        std::string ua = std::string("MaaWeb/") + maaweb::webui::kWebUiVersion;
        if (method != "GET" && method != "HEAD") {
            ua = "MaaCore/test";
            req.body = std::string("a\0b", 3);
            req.headers = { { "uSeR-aGeNt", ua }, { "Content-Type", "application/json" },
                { "X-Penguin-Idempotency-Key", "key-1" } };
        }
        const auto res = client.send(req);
        REQUIRE(res.transport_ok);
        CHECK(res.status == 200);
        CHECK(res.body == req.body);
        CHECK(values(res, "x-method") == std::vector<std::string> { method });
        CHECK(values(res, "x-ua") == std::vector<std::string> { ua });
        CHECK(values(res, "x-ua-count") == std::vector<std::string> { "1" });
        if (!req.body.empty()) {
            CHECK(values(res, "x-type") == std::vector<std::string> { "application/json" });
            CHECK(values(res, "x-key") == std::vector<std::string> { "key-1" });
        }
    }
}

TEST_CASE("HttpClient：HTTP 状态独立于传输结果，重定向只保留最终响应头")
{
    LoopbackServer server;
    server.server.Get("/redirect", [](const auto&, auto& res) {
        res.set_header("X-First", "discard");
        res.set_redirect("/200");
    });
    server.server.Get("/loop", [](const auto&, auto& res) { res.set_redirect("/loop"); });
    server.server.Get("/file", [](const auto&, auto& res) { res.set_redirect("file:///not-http"); });
    server.server.Get(R"(/(\d+))", [](const auto& req, auto& res) {
        res.status = std::stoi(req.matches[1].str());
        res.set_header("X-Item", "a");
        res.set_header("X-Item", "b");
        res.set_content("response", "text/plain");
    });
    server.start();
    CurlHttpClient client;
    for (int status : { 200, 404, 429, 503 }) {
        const auto res = client.send(local_request(server, "/" + std::to_string(status)));
        REQUIRE(res.transport_ok);
        CHECK(res.status == status);
        CHECK(res.error_kind == HttpError::None);
        CHECK(res.body == "response");
    }
    auto req = local_request(server, "/redirect");
    const auto redirect = client.send(req);
    CHECK(redirect.transport_ok);
    CHECK(redirect.status == 302);
    req.follow_redirects = true;
    const auto final = client.send(req);
    REQUIRE(final.transport_ok);
    CHECK(final.status == 200);
    CHECK(values(final, "x-first").empty());
    CHECK(values(final, "x-item") == std::vector<std::string> { "a", "b" });
    for (const auto* path : { "/loop", "/file" }) {
        auto bad = local_request(server, path);
        bad.follow_redirects = true;
        CHECK_FALSE(client.send(bad).transport_ok);
    }
}

TEST_CASE("HttpClient：定长与分块响应保留限额内的前缀和响应头")
{
    LoopbackServer server;
    server.server.Get("/fixed", [](const auto&, auto& res) {
        res.set_header("X-Trace", "ok");
        res.set_content("abcdef", "text/plain");
    });
    server.server.Get("/chunked", [](const auto&, auto& res) {
        res.set_header("X-Trace", "ok");
        res.set_chunked_content_provider("text/plain", [](std::size_t offset, httplib::DataSink& sink) {
            if (offset == 6) {
                sink.done();
                return true;
            }
            return sink.write("abcdef" + offset, 3);
        });
    });
    server.start();
    for (const auto* path : { "/fixed", "/chunked" }) {
        for (std::size_t limit : { 0, 4, 6, 7 }) {
            CAPTURE(path);
            CAPTURE(limit);
            auto req = local_request(server, path);
            req.max_response_bytes = limit;
            const auto res = CurlHttpClient { }.send(req);
            REQUIRE(res.transport_ok);
            CHECK(res.status == 200);
            CHECK(res.error_kind == HttpError::None);
            CHECK(res.body_truncated == (limit < 6));
            CHECK(res.body == std::string("abcdef").substr(0, limit));
            CHECK(values(res, "x-trace") == std::vector<std::string> { "ok" });
        }
    }
}

TEST_CASE("HttpClient：请求前及在途取消、超时、连接失败")
{
    std::stop_source source;
    std::atomic<int> hits { 0 };
    LoopbackServer server;
    server.server.Get("/", [&](const auto&, auto& res) {
        ++hits;
        source.request_stop();
        res.set_content("response", "text/plain");
    });
    server.server.Get("/slow", [](const auto&, auto& res) {
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
        res.set_content("late", "text/plain");
    });
    server.start();
    CurlHttpClient client;
    const auto req = local_request(server);
    const auto cancelled = client.send(req, source.get_token());
    CHECK_FALSE(cancelled.transport_ok);
    CHECK(cancelled.error_kind == HttpError::Cancelled);
    CHECK(client.send(req, source.get_token()).error_kind == HttpError::Cancelled);
    CHECK(hits == 1);
    auto slow = local_request(server, "/slow");
    slow.total_timeout_ms = 30;
    CHECK(client.send(slow).error_kind == HttpError::Timeout);
    server.stop();
    const auto refused = client.send(req);
    CHECK_FALSE(refused.transport_ok);
    CHECK(refused.status == 0);
    CHECK(refused.error_kind == HttpError::Connection);
}

TEST_CASE("HttpClient：非法协议、URL、请求头与超时在发送前拒绝")
{
    CurlHttpClient client;
    HttpRequest req;
    for (const auto* url : { "", "127.0.0.1", "ftp://127.0.0.1", "file:///tmp/example", "http://user:password@127.0.0.1" }) {
        req.url = url;
        CHECK(client.send(req).error_kind == HttpError::InvalidRequest);
    }
    req.url = "http://127.0.0.1/";
    req.use_environment_proxy = false;
    req.headers = { { "Bad Name", "value" } };
    CHECK(client.send(req).error_kind == HttpError::InvalidRequest);
    req.headers = { { "X-Test", "value\r\nOther: value" } };
    CHECK(client.send(req).error_kind == HttpError::InvalidRequest);
    req.headers.clear();
    req.total_timeout_ms = 0;
    CHECK(client.send(req).error_kind == HttpError::InvalidRequest);
}

TEST_CASE("HttpClient：同一客户端并发请求互不影响")
{
    LoopbackServer server;
    server.server.Post("/", [](const auto& req, auto& res) { res.set_content(req.body, "text/plain"); });
    server.start();
    CurlHttpClient client;
    std::vector<std::future<HttpResponse>> responses;
    for (int i = 0; i < 6; ++i) {
        responses.push_back(std::async(std::launch::async, [&, i] {
            auto req = local_request(server);
            req.method = "POST";
            req.body = std::to_string(i);
            return client.send(req);
        }));
    }
    for (int i = 0; i < 6; ++i)
        CHECK(responses[i].get().body == std::to_string(i));
}

TEST_CASE("HttpClient：日志和错误摘要不包含路径、查询、头或正文")
{
    CaptureLog log;
    LoopbackServer server;
    server.server.Post("/secret-path", [](const auto&, auto& res) {
        res.set_header("X-Id", "secret-id");
        res.set_content("secret-response", "text/plain");
    });
    server.start();
    auto req = local_request(server, "/secret-path?token=secret-query");
    req.method = "POST";
    req.headers = { { "Authorization", "Bearer secret-token" }, { "Cookie", "secret-cookie" } };
    req.body = "secret-body";
    CurlHttpClient client;
    REQUIRE(client.send(req).body == "secret-response");
    server.stop();
    const auto failed = client.send(req);
    CHECK_FALSE(failed.error.empty());
    CHECK(failed.error.find("secret") == std::string::npos);
    CHECK(log.output.str().find("HTTP POST http://127.0.0.1") != std::string::npos);
    CHECK(log.output.str().find("secret") == std::string::npos);
}
