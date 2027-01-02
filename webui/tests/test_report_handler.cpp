#include "bus/event_bus.h"
#include "bus/event_normalizer.h"
#include "capture_log.h"
#include "config/config_store.h"
#include "loopback_server.h"
#include "net/http_queue.h"
#include "tasks/queue_control.h"
#include "tasks/report_handler.h"
#include "test_util.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <chrono>
#include <functional>
#include <future>
#include <memory>
#include <utility>
#include <vector>

namespace {

using namespace maaweb::webui;
using namespace std::chrono_literals;
using Json = nlohmann::json;

Json report(const char* subtask = "ReportToPenguinStats")
{
    return { { "subtask", subtask },
        { "url", "https://penguin-stats.io/secret-path?secret-query=%2F" },
        { "headers", { { "authorization", "PenguinID secret-id" }, { "User-Agent", "MAA" }, { "X-Penguin-Idempotency-Key", "secret-key" }, { "ignore", 1 } } },
        { "body", R"({"uuid":"secret-body"})" } };
}

net::HttpResponse reply(long status, net::HttpHeaders headers = { })
{
    net::HttpResponse response;
    response.transport_ok = true;
    response.status = status;
    response.headers = std::move(headers);
    return response;
}

struct Transport final : net::HttpTransport {
    std::vector<net::HttpRequest> requests;
    std::function<net::HttpResponse(net::HttpRequest, std::stop_token)> respond;

    net::HttpResponse send(const net::HttpRequest& request, std::stop_token stop) override
    {
        requests.push_back(request);
        return respond ? respond(request, stop) : reply(400);
    }
};

struct Harness {
    maaweb::test::TempDir tmp;
    config::ConfigStore store { tmp.path / "maaweb.json" };
    Transport transport;
    net::HttpQueue queue { transport };
    bool pc = false;
    std::vector<bus::Event> frames;
    bus::EventBus events {
        [this](const auto& type, const auto& data) { frames.push_back({ type, data }); },
        nullptr, bus::EventNormalizer { { } }
    };
    std::unique_ptr<tasks::ReportHandler> handler;

    Harness()
    {
        REQUIRE(store.load_and_init().ok);
        handler = std::make_unique<tasks::ReportHandler>(store, queue, [this](const Json& payload) { events.publish("report_failed", payload); }, [this] { return pc; });
        events.add_listener(std::bind_front(&tasks::ReportHandler::on_event, handler.get()));
        events.start();
    }

    ~Harness() { stop(); }

    void stop()
    {
        queue.stop();
        events.request_stop_and_drain();
        handler.reset();
    }

    void finish(std::size_t expected)
    {
        REQUIRE(maaweb::test::eventually_true([&] {
            const auto s = queue.stats();
            return s.succeeded + s.failed >= expected;
        }));
        stop();
        CHECK(queue.stats().dropped == 0);
    }
};

} // namespace

TEST_CASE("ReportHandler：跳过未知、无效、PC 和 txwy 企鹅请求，txwy 一图流仍投递")
{
    Harness h;
    h.handler->on_event("subtask", report());
    h.handler->on_event("report.request", report("Unknown"));
    for (const auto& value : Json::array({ "", 3, nullptr, "ftp://localhost", "https://user@example.org" })) {
        auto data = report();
        data["url"] = value;
        h.handler->on_event("report.request", data);
    }
    auto data = report();
    data["body"] = "";
    h.handler->on_event("report.request", data);
    data["body"] = Json::object();
    h.handler->on_event("report.request", data);
    h.pc = true;
    h.handler->on_event("report.request", report());
    h.handler->on_event("report.request", report("ReportToYituliu"));
    h.pc = false;
    auto doc = h.store.document();
    doc["game"]["client_type"] = "txwy";
    REQUIRE(tasks::ConfigUpdate(doc).apply(h.store).ok);
    h.handler->on_event("report.request", report());
    auto yituliu = report("ReportToYituliu");
    yituliu["headers"]["AuTHoRizaTion"] = "  pENGUINid\tsecret-id";
    yituliu["headers"]["content-TYPE"] = "application/custom";
    h.handler->on_event("report.request", yituliu);
    h.finish(1);
    REQUIRE(h.transport.requests.size() == 1);
    const auto& request = h.transport.requests.front();
    CHECK(request.headers == net::HttpHeaders { { "User-Agent", "MAA" }, { "X-Penguin-Idempotency-Key", "secret-key" }, { "content-TYPE", "application/custom" } });
    CHECK(request.body == yituliu.at("body").get<std::string>());
    CHECK(h.frames.empty());
    CHECK(h.queue.stats().failed == 1);
}

TEST_CASE("ReportHandler：企鹅 4xx 回退保持请求，最终 2xx 的首个有效 ID 写回，日志脱敏")
{
    maaweb::test::CaptureLog log;
    Harness h;
    h.transport.respond = [&](const auto&, auto) {
        if (h.transport.requests.size() == 1)
            return reply(403, { { "x-penguin-set-penguinid", "secret-wrong" } });
        return reply(201, { { "x-penguin-set-penguinid", "" }, { "x-penguin-set-penguinid", "secret-new" }, { "x-penguin-set-penguinid", "secret-next" } });
    };
    auto data = report();
    data["url"] = "https://Penguin-Stats.IO:443/secret-path?next=https://penguin-stats.io/%2F";
    h.events.publish_raw(30000, data.dump());
    h.finish(1);
    REQUIRE(h.transport.requests.size() == 2);
    const auto& first = h.transport.requests.front();
    const auto& last = h.transport.requests.back();
    CHECK(first.url == data.at("url").get<std::string>());
    CHECK(last.url == "https://penguin-stats.cn:443/secret-path?next=https://penguin-stats.io/%2F");
    CHECK(first.method == "POST");
    CHECK(first.body == data.at("body").get<std::string>());
    CHECK(first.headers == net::HttpHeaders { { "User-Agent", "MAA" }, { "X-Penguin-Idempotency-Key", "secret-key" }, { "authorization", "PenguinID secret-id" }, { "Content-Type", "application/json; charset=utf-8" } });
    CHECK(last.headers == first.headers);
    CHECK(last.body == first.body);
    CHECK(h.frames.empty());
    CHECK(config::doc_third_party_penguin_id(h.store.document()) == "secret-new");
    CHECK(log.output.str().find("secret-") == std::string::npos);
}

TEST_CASE("ReportHandler：企鹅最终失败只广播一次，备域严格匹配 HTTPS 主机")
{
    Harness h;
    h.transport.respond = [](const auto&, auto) { return reply(503, { { "retry-after", "0" } }); };
    auto data = report();
    int attempts = 3;
    SUBCASE("主备均失败") { attempts = 6; }
    SUBCASE("前缀相似") { data["url"] = "https://penguin-stats.io.example.org/secret-path"; }
    SUBCASE("非 HTTPS") { data["url"] = "http://penguin-stats.io/secret-path"; }
    SUBCASE("查询内的域名") { data["url"] = "https://other.test/?to=https://penguin-stats.io"; }
    h.events.publish_raw(30000, data.dump());
    h.finish(1);
    CHECK(h.transport.requests.size() == static_cast<std::size_t>(attempts));
    REQUIRE(h.frames.size() == 1);
    CHECK(h.frames.front().type == "report_failed");
    const auto& event = h.frames.front().payload;
    CHECK(event.at("ts").is_number_integer());
    CHECK(event.at("subtask") == "ReportToPenguinStats");
    CHECK(event.at("attempts") == attempts);
    CHECK(event.at("status") == 503);
    CHECK(event.at("host").get<std::string>() == net::http_url_parts(data.at("url").get<std::string>())->host);
    CHECK(event.dump().find("secret-") == std::string::npos);
}

TEST_CASE("ReportHandler：无响应状态码时仅广播固定错误分类")
{
    maaweb::test::CaptureLog log;
    Harness h;
    h.transport.respond = [](const auto&, auto) {
        net::HttpResponse response;
        response.error_kind = net::HttpError::Initialization;
        response.error = "secret-detail";
        return response;
    };
    h.events.publish_raw(30000, report().dump());
    h.finish(1);
    REQUIRE(h.frames.size() == 1);
    const auto& event = h.frames.front().payload;
    CHECK(event.at("error") == "transport_error");
    CHECK_FALSE(event.contains("status"));
    CHECK(event.dump().find("secret-") == std::string::npos);
    CHECK(log.output.str().find("secret-") == std::string::npos);
}

TEST_CASE("ReportHandler：已有 ID、写盘失败、一图流均不改配置且不影响成功结果")
{
    maaweb::test::CaptureLog log;
    Harness h;
    auto data = report();
    SUBCASE("配置已有用户值")
    {
        auto doc = h.store.document();
        doc["third_party"]["penguin_id"] = "secret-user";
        REQUIRE(tasks::ConfigUpdate(doc).apply(h.store).ok);
    }
    SUBCASE("无法创建备份")
    {
        REQUIRE(std::filesystem::create_directory(h.tmp.path / "maaweb.json.bak"));
    }
    SUBCASE("一图流返回同名响应头")
    {
        data["subtask"] = "ReportToYituliu";
        data["headers"]["authorization"] = "Bearer secret-other";
    }
    const auto before = h.store.document();
    h.transport.respond = [](const auto&, auto) {
        return reply(200, { { "x-penguin-set-penguinid", "secret-new" } });
    };
    h.events.publish_raw(30000, data.dump());
    h.finish(1);
    CHECK(h.store.document() == before);
    CHECK(h.queue.stats().succeeded == 1);
    CHECK(h.frames.empty());
    if (data.at("subtask") == "ReportToYituliu") {
        const auto& headers = h.transport.requests.at(0).headers;
        CHECK(std::ranges::find(headers, net::HttpHeaders::value_type { "authorization", "Bearer secret-other" }) != headers.end());
    }
    CHECK(log.output.str().find("secret-") == std::string::npos);
}

TEST_CASE("ReportHandler：停机取消及迟到请求无失败通知")
{
    std::promise<void> started;
    Harness h;
    h.transport.respond = [&](const auto&, std::stop_token stop) {
        started.set_value();
        std::promise<void> cancelled;
        std::stop_callback callback(stop, [&] { cancelled.set_value(); });
        cancelled.get_future().wait();
        net::HttpResponse result;
        result.error_kind = net::HttpError::Cancelled;
        return result;
    };
    h.events.publish_raw(30000, report().dump());
    REQUIRE(started.get_future().wait_for(3s) == std::future_status::ready);
    h.queue.stop(0ms);
    h.events.publish_raw(30000, report().dump());
    h.stop();
    CHECK(h.transport.requests.size() == 1);
    CHECK(h.queue.stats().failed == 1);
    CHECK(h.frames.empty());
}

TEST_CASE("ReportHandler：原始上报经真实 HttpQueue / libcurl 到回环服务，退出前完成回写")
{
    maaweb::test::CaptureLog log;
    maaweb::test::LoopbackServer server;
    server.server.Post("/secret-path", [](const httplib::Request& req, httplib::Response& res) {
        if (req.body != report().at("body").get<std::string>() || req.get_header_value("Authorization") != "PenguinID secret-id"
            || req.get_header_value("Content-Type") != "application/json; charset=utf-8"
            || req.get_header_value("X-Penguin-Idempotency-Key") != "secret-key") {
            res.status = 400;
            return;
        }
        res.set_header("X-Penguin-Set-PenguinID", "secret-new");
        res.set_content("secret-response", "text/plain");
    });
    server.start();
    Harness h;
    h.transport.respond = [](net::HttpRequest request, std::stop_token stop) {
        request.use_environment_proxy = false;
        return net::CurlHttpClient { }.send(request, stop);
    };
    auto data = report();
    data["url"] = "http://127.0.0.1:" + std::to_string(server.port) + "/secret-path?secret-query=1";
    h.events.publish_raw(30000, data.dump());
    h.finish(1);
    server.stop();
    CHECK(h.frames.empty());
    CHECK(h.queue.stats().succeeded == 1);
    const auto disk = Json::parse(maaweb::test::read_text(h.tmp.path / "maaweb.json"));
    CHECK(config::doc_third_party_penguin_id(disk) == "secret-new");
    CHECK(h.store.document() == disk);
    CHECK(log.output.str().find("secret-") == std::string::npos);
}
