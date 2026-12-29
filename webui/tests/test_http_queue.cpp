#include "capture_log.h"
#include "loopback_server.h"
#include "net/http_queue.h"

#include <doctest/doctest.h>

#include <atomic>
#include <chrono>
#include <future>
#include <limits>
#include <memory>
#include <stdexcept>
#include <thread>

namespace {

using namespace maaweb::webui::net;
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

struct Transport final : HttpTransport {
    std::function<HttpResponse(const HttpRequest&, std::stop_token)> fn;

    HttpResponse send(const HttpRequest& request, std::stop_token stop) override
    {
        return fn(request, stop);
    }
};

HttpResponse reply(long status, HttpHeaders headers = { })
{
    HttpResponse res;
    res.transport_ok = true;
    res.status = status;
    res.headers = std::move(headers);
    return res;
}

HttpResponse error(HttpError kind)
{
    HttpResponse res;
    res.error_kind = kind;
    res.error = "transport error";
    return res;
}

HttpJob make_job(std::string body = { })
{
    HttpJob job;
    job.source = "report";
    job.subtask = "ReportToPenguinStats";
    job.targets = { "https://primary.test/report" };
    job.body = std::move(body);
    job.retry.backoff_base_ms = 0;
    job.retry.jitter = false;
    return job;
}

HttpJobResult submit(HttpQueue& queue, HttpJob job)
{
    auto done = std::make_shared<std::promise<HttpJobResult>>();
    auto result = done->get_future();
    job.on_result = [done](const auto& r) { done->set_value(r); };
    REQUIRE(queue.enqueue(std::move(job)));
    REQUIRE(result.wait_for(3s) == std::future_status::ready);
    return result.get();
}

HttpResponse send_local(HttpRequest request, std::stop_token stop)
{
    request.use_environment_proxy = false;
    return CurlHttpClient { }.send(request, stop);
}

} // namespace

TEST_CASE("HttpQueue：重试上限、跨目标重置计数、幂等键与二进制体保持不变")
{
    std::vector<HttpRequest> sent;
    Transport transport;
    transport.fn = [&](const auto& request, auto) {
        sent.push_back(request);
        switch (sent.size()) {
        case 1:
            return error(HttpError::Connection);
        case 2:
            return error(HttpError::Timeout);
        case 3:
            return error(HttpError::Other);
        case 4:
        case 5:
            return reply(503, { { "x-old", "discard" } });
        default:
            return reply(201, { { "x-id", "a" }, { "x-id", "b" } });
        }
    };
    HttpQueue queue(transport);
    auto job = make_job(std::string("a\0b", 3));
    job.targets.push_back("https://backup.test/report");
    job.headers = { { "X-Penguin-Idempotency-Key", "key" }, { "User-Agent", "MaaCore/test" } };
    job.method = "PUT";
    job.total_timeout_ms = 321;
    job.connect_timeout_ms = 123;
    const auto result = submit(queue, job);
    CHECK(result.source == job.source);
    CHECK(result.subtask == job.subtask);
    CHECK(result.ok);
    CHECK_FALSE(result.cancelled);
    CHECK(result.error.empty());
    CHECK(result.status == 201);
    CHECK(result.attempts == 6);
    CHECK(result.target_index == 1);
    CHECK(result.response_headers == HttpHeaders { { "x-id", "a" }, { "x-id", "b" } });
    REQUIRE(sent.size() == 6);
    for (std::size_t i = 0; i < sent.size(); ++i) {
        CHECK(sent[i].url == job.targets[i / 3]);
        CHECK(sent[i].headers == job.headers);
        CHECK(sent[i].body == job.body);
        CHECK(sent[i].method == "PUT");
        CHECK(sent[i].connect_timeout_ms == 123);
        CHECK(sent[i].total_timeout_ms == 321);
        CHECK(sent[i].max_response_bytes == 16 * 1024);
        CHECK_FALSE(sent[i].follow_redirects);
    }
}

TEST_CASE("HttpQueue：状态码、传输错误与目标回退策略")
{
    Transport transport;
    HttpResponse response;
    transport.fn = [&](const auto&, auto) { return response; };
    HttpQueue queue(transport);
    auto job = make_job();
    job.targets.push_back("https://backup.test");
    response = reply(404);
    CHECK(submit(queue, job).attempts == 1);
    job.retry.fallback_on_client_error = true;
    CHECK(submit(queue, job).attempts == 2);
    response = reply(302);
    CHECK(submit(queue, job).attempts == 1);
    response = reply(500);
    const auto result = submit(queue, job);
    CHECK_FALSE(result.ok);
    CHECK(result.attempts == 6);
    CHECK(result.target_index == -1);
    CHECK(result.status == 500);
    CHECK(result.error == "HTTP 500");
    job.retry.fallback_on_client_error = false;
    response = reply(429);
    CHECK(submit(queue, job).attempts == 6);
    job.retry.retry_on_429 = false;
    CHECK(submit(queue, job).attempts == 1);
    for (auto kind : { HttpError::InvalidRequest, HttpError::Initialization, HttpError::Cancelled }) {
        response = error(kind);
        auto failure = submit(queue, job);
        CHECK(failure.attempts == 1);
        CHECK(failure.cancelled == (kind == HttpError::Cancelled));
        CHECK(failure.error == "transport error");
    }
    CHECK(queue.stats().failed == 9);
}

TEST_CASE("HttpQueue：重试时传输抛异常，清除前次响应且不泄漏异常详情")
{
    maaweb::test::CaptureLog log;
    int calls = 0;
    Transport transport;
    transport.fn = [&](const auto&, auto) {
        if (++calls == 1)
            return reply(503, { { "x-id", "secret-id" } });
        if (calls == 2)
            throw std::runtime_error("secret-url");
        return reply(200);
    };
    HttpQueue queue(transport);
    const auto result = submit(queue, make_job());
    CHECK_FALSE(result.ok);
    CHECK(result.attempts == 2);
    CHECK(result.status == 0);
    CHECK(result.response_headers.empty());
    CHECK_FALSE(result.error.empty());
    CHECK(result.error.find("secret") == std::string::npos);
    CHECK(submit(queue, make_job()).ok);
    queue.stop();
    CHECK(log.output.str().find("secret") == std::string::npos);
}

TEST_CASE("HttpQueue：Retry-After 秒数与 HTTP-date 优先、封顶，非法值按指数退避")
{
    for (const auto* header : { "2", "9999999999999999999999", "Tue, 01 Jan 2036 00:00:00 GMT",
             "Sun, 06 Nov 1994 08:49:37 GMT", "0", "invalid" }) {
        CAPTURE(header);
        const std::string value(header);
        const bool past = value.starts_with("Sun") || value == "0";
        const bool invalid = value == "invalid";
        std::vector<Clock::time_point> times;
        Transport transport;
        transport.fn = [&](const auto&, auto) {
            times.push_back(Clock::now());
            return times.size() < 3 ? reply(429, { { "retry-after", value } }) : reply(204);
        };
        HttpQueue queue(transport);
        auto job = make_job();
        job.retry.backoff_base_ms = past ? 10000 : 8;
        job.retry.backoff_factor = 2;
        job.retry.backoff_max_ms = past ? 10000 : 40;
        REQUIRE(submit(queue, job).ok);
        REQUIRE(times.size() == 3);
        if (!past) {
            CHECK(times[1] - times[0] >= (invalid ? 8ms : 40ms));
            CHECK(times[2] - times[1] >= (invalid ? 16ms : 40ms));
        }
    }
}

TEST_CASE("HttpQueue：非法目标和策略整项拒绝，拒绝不计入 dropped")
{
    Transport transport;
    CHECK_THROWS_AS(HttpQueue(transport, { 0, 1 }), std::invalid_argument);
    CHECK_THROWS_AS(HttpQueue(transport, { 1, 0 }), std::invalid_argument);
    HttpQueue queue(transport);
    CHECK_FALSE(queue.enqueue({ }));
    for (const auto* target : { "", "file:///data", "https:/path", "http:///path", "http://user:pass@host", "host" }) {
        auto job = make_job();
        job.targets.push_back(target);
        CHECK_FALSE(queue.enqueue(job));
    }
    auto job = make_job();
    job.retry.max_attempts_per_target = 0;
    CHECK_FALSE(queue.enqueue(job));
    job.retry = { };
    job.retry.backoff_factor = std::numeric_limits<double>::infinity();
    CHECK_FALSE(queue.enqueue(job));
    job.retry = { };
    job.retry.backoff_base_ms = -1;
    CHECK_FALSE(queue.enqueue(job));
    queue.stop();
    CHECK_FALSE(queue.enqueue(make_job()));
    CHECK(queue.stats().dropped == 0);
    CHECK(queue.stats().failed == 0);
}

TEST_CASE("HttpQueue：满载只淘汰最旧待发项，结果回调可查询统计，回调异常不影响后续任务")
{
    std::promise<void> entered, release;
    auto gate = release.get_future();
    std::vector<std::string> sent;
    Transport transport;
    transport.fn = [&](const auto& request, auto) {
        sent.push_back(request.body);
        if (sent.size() == 1) {
            entered.set_value();
            gate.wait_for(3s);
        }
        return reply(200);
    };
    int callbacks = 0;
    std::size_t observed = 0;
    std::promise<void> done;
    HttpQueue queue(transport, { 2, 1 });
    auto job = make_job("first");
    job.on_result = [&](const auto&) {
        ++callbacks;
        observed = queue.stats().succeeded;
        throw std::runtime_error("callback");
    };
    REQUIRE(queue.enqueue(job));
    REQUIRE(entered.get_future().wait_for(2s) == std::future_status::ready);
    job.body = "dropped";
    REQUIRE(queue.enqueue(job));
    REQUIRE(queue.enqueue(make_job("third")));
    job.body = "fourth";
    job.on_result = [&](const auto&) {
        ++callbacks;
        done.set_value();
    };
    REQUIRE(queue.enqueue(job));
    const auto stats = queue.stats();
    CHECK(stats.in_flight == 1);
    CHECK(stats.queued == 2);
    CHECK(stats.dropped == 1);
    release.set_value();
    REQUIRE(done.get_future().wait_for(2s) == std::future_status::ready);
    queue.stop();
    CHECK(sent == std::vector<std::string> { "first", "third", "fourth" });
    CHECK(callbacks == 2);
    CHECK(observed == 1);
    CHECK(queue.stats().succeeded == 3);
}

TEST_CASE("HttpQueue：并发提交与两个 worker 在预算内排空，停机丢弃未开始项")
{
    std::promise<void> release;
    auto gate = release.get_future().share();
    std::atomic<int> calls = 0;
    std::promise<void> entered;
    Transport transport;
    transport.fn = [&](const auto&, auto stop) {
        if (++calls == 2)
            entered.set_value();
        gate.wait_for(3s);
        return stop.stop_requested() ? error(HttpError::Cancelled) : reply(200);
    };
    std::atomic<int> callbacks = 0;
    HttpQueue queue(transport, { 64, 2 });
    auto produce = [&] {
        auto job = make_job();
        job.on_result = [&](const auto&) { ++callbacks; };
        for (int i = 0; i < 16; ++i) {
            if (!queue.enqueue(job))
                return false;
        }
        return true;
    };
    auto other = std::async(std::launch::async, produce);
    REQUIRE(produce());
    REQUIRE(other.get());
    REQUIRE(entered.get_future().wait_for(2s) == std::future_status::ready);
    CHECK(queue.stats().in_flight == 2);
    auto shutdown = std::async(std::launch::async, [&] { queue.stop(); });
    const auto deadline = Clock::now() + 1s;
    while (queue.stats().queued && Clock::now() < deadline)
        std::this_thread::yield();
    CHECK_FALSE(queue.enqueue(make_job()));
    release.set_value();
    queue.stop();
    shutdown.get();
    CHECK(calls == 2);
    CHECK(callbacks == 2);
    CHECK(queue.stats().succeeded == 2);
    CHECK(queue.stats().dropped == 30);
    CHECK(queue.stats().in_flight == 0);
}

TEST_CASE("HttpQueue：停机预算耗尽中断退避，不再重试或回退")
{
    std::promise<void> entered;
    Transport transport;
    transport.fn = [&](const auto&, auto) {
        entered.set_value();
        return reply(503);
    };
    HttpJobResult result;
    HttpQueue queue(transport);
    auto job = make_job();
    job.retry.backoff_base_ms = 30000;
    job.targets.push_back("https://backup.test");
    job.on_result = [&](const auto& r) { result = r; };
    REQUIRE(queue.enqueue(job));
    REQUIRE(entered.get_future().wait_for(2s) == std::future_status::ready);
    const auto start = Clock::now();
    queue.stop(20ms);
    CHECK(Clock::now() - start >= 20ms);
    CHECK(Clock::now() - start < 2s);
    CHECK(result.cancelled);
    CHECK(result.attempts == 1);
    CHECK(queue.stats().failed == 1);
}

TEST_CASE("HttpQueue：本机真实重试、回退、响应截断及日志脱敏")
{
    maaweb::test::CaptureLog log;
    maaweb::test::LoopbackServer server;
    std::atomic<int> primary = 0;
    server.server.Post("/secret-path", [&](const auto&, auto& res) {
        res.status = ++primary == 1 ? 503 : 429;
        res.set_header("Retry-After", "0");
        res.set_header("X-Old", "secret-old");
    });
    server.server.Post("/backup", [](const auto& req, auto& res) {
        if (req.body != "secret-body" || req.get_header_value("X-Penguin-Idempotency-Key") != "secret-key")
            res.status = 400;
        res.set_header("X-Penguin-Set-PenguinId", "secret-id");
        res.set_content("secret-response", "text/plain");
    });
    server.start();
    const auto origin = "http://127.0.0.1:" + std::to_string(server.port);
    Transport transport;
    transport.fn = send_local;
    HttpQueue queue(transport);
    auto job = make_job("secret-body");
    job.targets = { origin + "/secret-path?token=secret-token", origin + "/backup" };
    job.headers = { { "X-Penguin-Idempotency-Key", "secret-key" }, { "Authorization", "Bearer secret-auth" } };
    job.retry.max_attempts_per_target = 2;
    job.retry.backoff_base_ms = 10000;
    job.max_response_bytes = 1;
    const auto result = submit(queue, job);
    queue.stop();
    CHECK(result.ok);
    CHECK(result.attempts == 3);
    CHECK(result.target_index == 1);
    bool found = false;
    for (const auto& [name, value] : result.response_headers) {
        CHECK(name != "x-old");
        if (name == "x-penguin-set-penguinid" && value == "secret-id")
            found = true;
    }
    CHECK(found);
    CHECK(log.output.str().find("HttpQueue") != std::string::npos);
    CHECK(log.output.str().find("secret") == std::string::npos);
}

TEST_CASE("HttpQueue：本机真实超时重试、在途取消与析构回收")
{
    std::promise<void> entered, cancelled;
    auto release = cancelled.get_future();
    maaweb::test::LoopbackServer server;
    server.server.Post("/slow", [](const auto&, auto&) { std::this_thread::sleep_for(150ms); });
    server.server.Post("/cancel", [&](const auto&, auto& res) {
        entered.set_value();
        release.wait_for(2s);
        res.set_content("late", "text/plain");
    });
    server.start();
    const auto origin = "http://127.0.0.1:" + std::to_string(server.port);
    Transport transport;
    transport.fn = [&](const auto& req, auto stop) {
        std::stop_callback cancel(stop, [&] { cancelled.set_value(); });
        return send_local(req, stop);
    };
    HttpJobResult result;
    HttpQueue queue(transport);
    auto job = make_job();
    job.targets = { origin + "/slow" };
    job.total_timeout_ms = 30;
    job.retry.max_attempts_per_target = 2;
    const auto timeout = submit(queue, job);
    CHECK_FALSE(timeout.ok);
    CHECK(timeout.attempts == 2);
    CHECK_FALSE(timeout.error.empty());
    job.targets = { origin + "/cancel" };
    job.total_timeout_ms = 5000;
    job.on_result = [&](const auto& r) { result = r; };
    REQUIRE(queue.enqueue(job));
    REQUIRE(entered.get_future().wait_for(2s) == std::future_status::ready);
    queue.stop(0ms);
    CHECK_FALSE(result.ok);
    CHECK(result.cancelled);
    CHECK(result.attempts == 1);
    CHECK(queue.stats().failed == 2);
}
