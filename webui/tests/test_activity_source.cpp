#include "loopback_server.h"
#include "net/http_client.h"
#include "resources/activity_source.h"
#include "resources/stage_catalog.h"
#include "test_util.h"

#include <doctest/doctest.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <map>
#include <mutex>
#include <stop_token>
#include <string>
#include <thread>
#include <vector>

#ifndef _WIN32
#include <sys/stat.h>
#endif

namespace {

using maaweb::test::eventually_true;
using maaweb::test::LoopbackServer;
using maaweb::test::read_text;
using maaweb::test::TempDir;
using maaweb::test::write_text;
using maaweb::webui::net::HttpError;
using maaweb::webui::net::HttpRequest;
using maaweb::webui::net::HttpResponse;
using maaweb::webui::net::HttpTransport;
using maaweb::webui::resources::ActivitySourceOptions;
using maaweb::webui::resources::StageActivitySource;
using Json = nlohmann::json;

constexpr std::int64_t kBaseNow = 1'766'700'000'000LL; // 2025-12-22 UTC 附近，测试均相对此偏移

struct AtomicClock {
    std::atomic<std::int64_t> value { kBaseNow };
    std::int64_t get() const { return value.load(); }
    void add(std::int64_t delta) { value.fetch_add(delta); }
};

class FakeTransport : public HttpTransport {
public:
    std::function<HttpResponse(const HttpRequest&, std::stop_token)> handler;
    std::atomic<int> calls { 0 };

    HttpResponse send(const HttpRequest& request, std::stop_token stop) override
    {
        ++calls;
        {
            std::lock_guard lock(mutex);
            requests.push_back(request);
        }
        return handler ? handler(request, stop) : HttpResponse { };
    }

    std::vector<HttpRequest> snapshot_requests() const
    {
        std::lock_guard lock(mutex);
        return requests;
    }

private:
    mutable std::mutex mutex;
    std::vector<HttpRequest> requests;
};

struct Gate {
    mutable std::mutex mutex;
    std::condition_variable cv;
    bool entered = false;
    bool release = false;

    bool wait(std::stop_token stop, std::atomic<bool>* cancelled = nullptr)
    {
        std::unique_lock lock(mutex);
        entered = true;
        cv.notify_all();
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (!release && std::chrono::steady_clock::now() < deadline) {
            if (stop.stop_requested()) {
                if (cancelled != nullptr) {
                    cancelled->store(true);
                }
                return false;
            }
            cv.wait_for(lock, std::chrono::milliseconds(5));
        }
        return release;
    }

    void open()
    {
        {
            std::lock_guard lock(mutex);
            release = true;
        }
        cv.notify_all();
    }

    bool has_entered() const
    {
        std::lock_guard lock(mutex);
        return entered;
    }
};

HttpResponse http_200(std::string body, std::string etag = { })
{
    HttpResponse res;
    res.transport_ok = true;
    res.status = 200;
    res.body = std::move(body);
    if (!etag.empty()) {
        res.headers.emplace_back("etag", std::move(etag));
    }
    return res;
}

HttpResponse http_status(long status)
{
    HttpResponse res;
    res.transport_ok = true;
    res.status = status;
    return res;
}

std::string activity_body(std::string_view stage_value, std::string_view start = "2026/01/01 00:00:00",
    std::string_view expire = "2099/01/01 00:00:00", int tz = 8)
{
    return Json {
        { "Official",
            { { "sideStoryStage",
                { { "G",
                    { { "Activity",
                          { { "Tip", "tip" }, { "StageName", "name" },
                              { "UtcStartTime", start }, { "UtcExpireTime", expire },
                              { "TimeZone", tz } } },
                        { "Stages", Json::array({ { { "Display", stage_value }, { "Value", stage_value } } }) } } } } } } },
        { "txwy", { { "sideStoryStage", Json::object() } } },
    }
        .dump();
}

ActivitySourceOptions make_options(const std::filesystem::path& cache_dir)
{
    ActivitySourceOptions options;
    options.cache_dir = cache_dir;
    options.primary_url = "https://primary.test/api/gui/StageActivityV2.json";
    options.fallback_url = "https://fallback.test/api/gui/StageActivityV2.json";
    options.initial_sync_budget = std::chrono::seconds(2);
    options.connect_timeout_ms = 1000;
    options.background_total_timeout_ms = 2000;
    options.retry_cooldown = std::chrono::minutes(1);
    return options;
}

bool has_header_value(const HttpRequest& req, const std::string& key, const std::string& value)
{
    for (const auto& [k, v] : req.headers) {
        if (k == key && v == value) {
            return true;
        }
    }
    return false;
}

bool has_header_key(const HttpRequest& req, const std::string& key)
{
    for (const auto& [k, v] : req.headers) {
        (void)v;
        if (k == key) {
            return true;
        }
    }
    return false;
}

std::string first_stage_value(const std::shared_ptr<const maaweb::webui::resources::StageActivityDocument>& doc)
{
    if (!doc) {
        return { };
    }
    const auto* section = doc->find_section("Official");
    if (section == nullptr || section->side_stories.empty()
        || section->side_stories.front().stages.empty()) {
        return { };
    }
    return section->side_stories.front().stages.front().value;
}

} // namespace

TEST_CASE("StageActivitySource：冷启动 200、磁盘缓存复用、TTL 过期与 ETag 304 刷新")
{
    TempDir tmp;
    const auto cache_dir = tmp.path / "cache" / "gui";
    const auto body_path = cache_dir / "StageActivityV2.json";
    AtomicClock clock;
    FakeTransport transport;
    transport.handler = [](const HttpRequest& req, std::stop_token) {
        if (req.url.find("primary.test") != std::string::npos) {
            return http_200(activity_body("S-200"), "\"etag-1\"");
        }
        return http_status(500);
    };

    auto options = make_options(cache_dir);
    {
        StageActivitySource source(&transport, options, [&] { return clock.get(); });
        const auto first = source.get("Official");
        REQUIRE(first.available());
        CHECK(first.source == "network");
        CHECK(first.stale == false);
        CHECK(first.fetched_at == clock.get());
        CHECK(first_stage_value(first.document) == "S-200");
        CHECK(std::filesystem::is_regular_file(body_path));
        CHECK(std::filesystem::is_regular_file(cache_dir / "StageActivityV2.meta.json"));
        CHECK(read_text(body_path) == activity_body("S-200"));
#ifndef _WIN32
        struct stat st { };
        REQUIRE(::stat(body_path.c_str(), &st) == 0);
        CHECK((static_cast<unsigned int>(st.st_mode) & 0777u) == 0600u);
#endif
        const auto reqs = transport.snapshot_requests();
        REQUIRE(reqs.size() == 1);
        CHECK(reqs[0].method == "GET");
        CHECK(!has_header_key(reqs[0], "If-None-Match"));
        CHECK(has_header_value(reqs[0], "Accept", "application/json"));

        // TTL 内重复 get 不重复发请求。
        clock.add(60LL * 60 * 1000);
        CHECK(source.get("Official").stale == false);
        CHECK(transport.calls.load() == 1);

        // 跨 TTL 后未 start worker：立即返回旧数据并标 stale，不在 get 内后台阻塞。
        clock.add(12LL * 60 * 60 * 1000);
        const auto stale_view = source.get("Official");
        CHECK(stale_view.available());
        CHECK(stale_view.stale == true);
        CHECK(transport.calls.load() == 1);

        // 显式 refresh_once 带 If-None-Match，304 只更新时间戳、source 回到 cache、正文不重写。
        transport.handler = [](const HttpRequest& req, std::stop_token) {
            if (has_header_value(req, "If-None-Match", "\"etag-1\"")) {
                return http_status(304);
            }
            return http_status(500);
        };
        REQUIRE(source.refresh_once());
        const auto after_304 = source.get("Official");
        CHECK(after_304.available());
        CHECK(after_304.source == "cache");
        CHECK(after_304.fetched_at == clock.get());
        CHECK(after_304.stale == false);
        CHECK(read_text(body_path) == activity_body("S-200"));
        const auto after_reqs = transport.snapshot_requests();
        CHECK(after_reqs.size() == 2);
        CHECK(has_header_value(after_reqs.back(), "If-None-Match", "\"etag-1\""));
    }

    // 新实例直接从磁盘恢复（断网也立即 available，source=cache 且使用持久化 fetched_at）。
    FakeTransport offline;
    offline.handler = [](const HttpRequest&, std::stop_token) {
        HttpResponse res;
        res.error_kind = HttpError::Connection;
        return res;
    };
    StageActivitySource disk_source(&offline, options, [&] { return clock.get(); });
    const auto from_disk = disk_source.get("Official");
    REQUIRE(from_disk.available());
    CHECK(from_disk.source == "cache");
    CHECK(from_disk.fetched_at == clock.get());
    CHECK(from_disk.stale == false);
    CHECK(first_stage_value(from_disk.document) == "S-200");
    CHECK(offline.calls.load() == 0);
}

TEST_CASE("StageActivitySource：sidecar 指纹不匹配时忽略旧 ETag，兼容手工替换缓存")
{
    TempDir tmp;
    const auto cache_dir = tmp.path / "cache" / "gui";
    FakeTransport first_transport;
    first_transport.handler = [](const HttpRequest&, std::stop_token) {
        return http_200(activity_body("OLD"), "\"old-etag\"");
    };
    {
        StageActivitySource source(&first_transport, make_options(cache_dir));
        REQUIRE(source.get("Official").available());
    }

    // 手工替换缓存正文（hash/size 变化），sidecar 旧 ETag 不可再信。
    write_text(cache_dir / "StageActivityV2.json", activity_body("MANUAL-NEW"));
    FakeTransport transport;
    transport.handler = [](const HttpRequest&, std::stop_token) {
        return http_200(activity_body("NET"), "\"new-etag\"");
    };
    StageActivitySource source(&transport, make_options(cache_dir));
    const auto manual_view = source.get("Official");
    REQUIRE(manual_view.available()); // 手工正文仍合法可读
    CHECK(manual_view.fetched_at.has_value()); // sidecar hash 不匹配 → 回落文件 mtime
    REQUIRE(source.refresh_once());
    const auto reqs = transport.snapshot_requests();
    REQUIRE(reqs.size() == 1);
    CHECK(!has_header_key(reqs.front(), "If-None-Match"));
    CHECK(first_stage_value(source.get("Official").document) == "NET");
}

TEST_CASE("StageActivitySource：主备切换、错误 JSON/截断拒绝写盘、全失败保留旧数据与冷却")
{
    TempDir tmp;
    const auto cache_dir = tmp.path / "cache" / "gui";
    AtomicClock clock;
    FakeTransport transport;
    transport.handler = [](const HttpRequest& req, std::stop_token) {
        if (req.url.find("primary.test") != std::string::npos) {
            return http_status(500);
        }
        return http_200(activity_body("FALLBACK-OK"), "\"fb-etag\"");
    };
    auto options = make_options(cache_dir);
    StageActivitySource source(&transport, options, [&] { return clock.get(); });
    source.start();
    const auto first = source.get("Official");
    REQUIRE(first.available());
    CHECK(first.source == "network");
    CHECK(first_stage_value(first.document) == "FALLBACK-OK");
    const auto first_reqs = transport.snapshot_requests();
    REQUIRE(first_reqs.size() == 2);
    CHECK(first_reqs[0].url.find("primary.test") != std::string::npos);
    CHECK(first_reqs[1].url.find("fallback.test") != std::string::npos);
    const std::string good_disk = read_text(cache_dir / "StageActivityV2.json");

    // 缓存过期后由 get 排入后台刷新；主返回错误 JSON、备返回截断正文：都不能覆盖有效缓存。
    transport.handler = [](const HttpRequest& req, std::stop_token) -> HttpResponse {
        if (req.url.find("primary.test") != std::string::npos) {
            return http_200(R"({"error":"rate_limit"})", "\"bad-etag\"");
        }
        HttpResponse res = http_200(activity_body("TRUNCATED"));
        res.body_truncated = true;
        return res;
    };
    clock.add(13LL * 60 * 60 * 1000);
    const auto stale_view = source.get("Official");
    CHECK(stale_view.available());
    CHECK(stale_view.stale == true);
    REQUIRE(eventually_true([&] { return source.get("Official").source == "cache"; }));
    const auto failed_reqs = transport.snapshot_requests();
    REQUIRE(failed_reqs.size() == 4);
    CHECK(failed_reqs[2].url.find("primary.test") != std::string::npos);
    CHECK(failed_reqs[3].url.find("fallback.test") != std::string::npos);
    CHECK(source.get("Official").available());
    CHECK(source.get("Official").source == "cache");
    CHECK(first_stage_value(source.get("Official").document) == "FALLBACK-OK");
    CHECK(read_text(cache_dir / "StageActivityV2.json") == good_disk);

    // 失败冷却内重复访问不再排入后台刷新。
    clock.add(30'000);
    CHECK(source.get("Official").available());
    CHECK(source.get("Official").stale == true);
    CHECK_FALSE(eventually_true([&] { return transport.calls.load() > 4; }, std::chrono::milliseconds(100)));

    // 冷却到期后首次访问触发且只触发一次补拉，备返回合法新 JSON 后成功恢复。
    clock.add(31'000);
    transport.handler = [](const HttpRequest& req, std::stop_token) {
        if (req.url.find("primary.test") != std::string::npos) {
            return http_200("not json at all", "\"x\"");
        }
        return http_200(activity_body("RECOVERED"), "\"fb-2\"");
    };
    const auto after_cooldown = source.get("Official");
    CHECK(after_cooldown.available());
    CHECK(after_cooldown.stale == true);
    for (int i = 0; i < 3; ++i) {
        CHECK(source.get("Official").available());
    }
    REQUIRE(eventually_true([&] {
        const auto view = source.get("Official");
        return view.available() && !view.stale && first_stage_value(view.document) == "RECOVERED";
    }));
    CHECK(transport.calls.load() == 6); // 初次 2 + 失败刷新 2 + 到期单次补拉 2
    source.stop();
}

TEST_CASE("StageActivitySource：无缓存首拉失败后冷却到期仅补拉一次，后台在途不阻塞读取")
{
    TempDir tmp;
    const auto cache_dir = tmp.path / "cache" / "gui";
    AtomicClock clock;
    FakeTransport transport;
    transport.handler = [](const HttpRequest&, std::stop_token) { return http_status(500); };
    auto options = make_options(cache_dir);
    StageActivitySource source(&transport, options, [&] { return clock.get(); });
    source.start();

    const auto failed = source.get("Official");
    CHECK(!failed.available());
    CHECK(failed.source == "none");
    CHECK(failed.fetched_at == std::nullopt);
    CHECK(transport.calls.load() == 2); // 主备各一次

    // 冷却内重复访问不触发补拉。
    clock.add(30'000);
    CHECK(!source.get("Official").available());
    CHECK_FALSE(eventually_true([&] { return transport.calls.load() > 2; }, std::chrono::milliseconds(100)));

    // 冷却到期后首次访问立即返回不可用，并排入唯一一次后台补拉。
    Gate gate;
    transport.handler = [&](const HttpRequest&, std::stop_token stop) {
        if (!gate.wait(stop)) {
            HttpResponse cancelled;
            cancelled.error_kind = HttpError::Cancelled;
            return cancelled;
        }
        return http_200(activity_body("BACKFILL"), "\"bf\"");
    };
    clock.add(31'000);
    const auto trigger_begin = std::chrono::steady_clock::now();
    const auto triggered = source.get("Official");
    const auto trigger_elapsed = std::chrono::steady_clock::now() - trigger_begin;
    CHECK(!triggered.available());
    CHECK(trigger_elapsed < std::chrono::milliseconds(500));
    REQUIRE(eventually_true([&] { return gate.has_entered(); }));
    CHECK(transport.calls.load() == 3);

    // 后台在途时并发读取立即返回当前（无）视图，不等待受控传输放行。
    std::atomic<bool> done { false };
    maaweb::webui::resources::ActivityDataView concurrent;
    std::jthread reader([&] {
        concurrent = source.get("Official");
        done.store(true);
    });
    const bool returned_before_release
        = eventually_true([&] { return done.load(); }, std::chrono::milliseconds(1000));
    gate.open();
    reader.join();
    REQUIRE(returned_before_release);
    CHECK(!concurrent.available());
    CHECK(concurrent.source == "none");
    CHECK(transport.calls.load() == 3);

    // 放行后正文更新；冷却到期后的补拉只执行这一轮。
    REQUIRE(eventually_true([&] {
        const auto view = source.get("Official");
        return view.available() && first_stage_value(view.document) == "BACKFILL";
    }));
    CHECK(transport.calls.load() == 3);
    source.stop();
}

TEST_CASE("StageActivitySource：正文 ETag 仅关联来源 URL，主备切回与重启不复用旧标签")
{
    SUBCASE("主站 A → 备站 B → 切回主站取回 A，同源 304 只更新元数据")
    {
        TempDir tmp;
        const auto cache_dir = tmp.path / "cache" / "gui";
        const auto body_path = cache_dir / "StageActivityV2.json";
        const auto meta_path = cache_dir / "StageActivityV2.meta.json";
        AtomicClock clock;
        FakeTransport transport;
        int phase = 0;
        auto options = make_options(cache_dir);
        transport.handler = [&](const HttpRequest& req, std::stop_token) -> HttpResponse {
            const bool primary = req.url == options.primary_url;
            if (phase == 0) {
                return primary ? http_200(activity_body("A"), "\"a\"") : http_status(500);
            }
            if (phase == 1) {
                return primary ? http_status(500) : http_200(activity_body("B"), "\"b\"");
            }
            if (phase == 2) {
                if (!primary) {
                    return http_status(500);
                }
                // 若仍带旧主站标签 a，服务端会误判正文仍是 A 并返回 304。
                if (has_header_value(req, "If-None-Match", "\"a\"")) {
                    return http_status(304);
                }
                return http_200(activity_body("A"), "\"a\"");
            }
            if (phase == 3) {
                if (!primary) {
                    return http_status(500);
                }
                if (has_header_value(req, "If-None-Match", "\"a\"")) {
                    return http_status(304);
                }
                return http_status(412);
            }
            return http_status(500);
        };

        StageActivitySource source(&transport, options, [&] { return clock.get(); });
        REQUIRE(source.get("Official").available());
        CHECK(first_stage_value(source.get("Official").document) == "A");

        phase = 1;
        clock.add(13LL * 60 * 60 * 1000);
        REQUIRE(source.refresh_once());
        CHECK(first_stage_value(source.get("Official").document) == "B");
        {
            const Json meta = Json::parse(read_text(meta_path));
            CHECK(meta["source_url"] == options.fallback_url);
            CHECK(meta["etag"] == "\"b\"");
            CHECK(!meta.contains("etags"));
        }
        auto reqs = transport.snapshot_requests();
        REQUIRE(reqs.size() == 3);
        CHECK(reqs[2].url == options.fallback_url);
        CHECK(!has_header_key(reqs[2], "If-None-Match"));

        phase = 2;
        REQUIRE(source.refresh_once());
        CHECK(first_stage_value(source.get("Official").document) == "A");
        reqs = transport.snapshot_requests();
        REQUIRE(reqs.size() == 4);
        CHECK(reqs.back().url == options.primary_url);
        CHECK(!has_header_key(reqs.back(), "If-None-Match"));
        {
            const Json meta = Json::parse(read_text(meta_path));
            CHECK(meta["source_url"] == options.primary_url);
            CHECK(meta["etag"] == "\"a\"");
        }

        phase = 3;
        const std::string disk_body_before = read_text(body_path);
        const auto old_fetched = source.get("Official").fetched_at;
        clock.add(1000);
        REQUIRE(source.refresh_once());
        reqs = transport.snapshot_requests();
        REQUIRE(reqs.size() == 5);
        CHECK(has_header_value(reqs.back(), "If-None-Match", "\"a\""));
        const auto verified = source.get("Official");
        CHECK(first_stage_value(verified.document) == "A");
        CHECK(verified.source == "cache");
        CHECK(verified.fetched_at == clock.get());
        CHECK(verified.fetched_at != old_fetched);
        CHECK(read_text(body_path) == disk_body_before);
        {
            const Json meta = Json::parse(read_text(meta_path));
            CHECK(meta["fetched_at"] == clock.get());
            CHECK(meta["source_url"] == options.primary_url);
            CHECK(meta["etag"] == "\"a\"");
        }
    }

    SUBCASE("备站返回无标签正文后重启读盘仍不携带旧主站标签")
    {
        TempDir tmp;
        const auto cache_dir = tmp.path / "cache" / "gui";
        const auto meta_path = cache_dir / "StageActivityV2.meta.json";
        AtomicClock clock;
        auto options = make_options(cache_dir);
        FakeTransport transport;
        int phase = 0;
        transport.handler = [&](const HttpRequest& req, std::stop_token) -> HttpResponse {
            const bool primary = req.url == options.primary_url;
            if (phase == 0) {
                return primary ? http_200(activity_body("A"), "\"a\"") : http_status(500);
            }
            return primary ? http_status(500) : http_200(activity_body("B"));
        };
        {
            StageActivitySource source(&transport, options, [&] { return clock.get(); });
            REQUIRE(source.get("Official").available());
            phase = 1;
            REQUIRE(source.refresh_once());
            CHECK(first_stage_value(source.get("Official").document) == "B");
            const Json meta = Json::parse(read_text(meta_path));
            CHECK(meta["source_url"] == options.fallback_url);
            CHECK(meta["etag"] == "");
        }

        bool saw_conditional = false;
        FakeTransport restored_transport;
        restored_transport.handler = [&](const HttpRequest& req, std::stop_token) {
            if (req.url == options.primary_url) {
                if (has_header_key(req, "If-None-Match")) {
                    saw_conditional = true;
                    return http_status(304);
                }
                return http_200(activity_body("A2"), "\"a2\"");
            }
            return http_status(500);
        };
        StageActivitySource restored(&restored_transport, options, [&] { return clock.get(); });
        const auto loaded = restored.get("Official");
        REQUIRE(loaded.available());
        CHECK(loaded.source == "cache");
        CHECK(first_stage_value(loaded.document) == "B");
        REQUIRE(restored.refresh_once());
        CHECK(!saw_conditional);
        CHECK(first_stage_value(restored.get("Official").document) == "A2");
    }

    SUBCASE("旧格式 etags 表无法证明与正文关联时保留正文并舍弃标签")
    {
        TempDir tmp;
        const auto cache_dir = tmp.path / "cache" / "gui";
        const auto meta_path = cache_dir / "StageActivityV2.meta.json";
        AtomicClock clock;
        auto options = make_options(cache_dir);
        FakeTransport first_transport;
        first_transport.handler = [&](const HttpRequest&, std::stop_token) {
            return http_200(activity_body("A"), "\"a\"");
        };
        {
            StageActivitySource source(&first_transport, options, [&] { return clock.get(); });
            REQUIRE(source.get("Official").available());
        }
        {
            Json meta = Json::parse(read_text(meta_path));
            meta.erase("source_url");
            meta.erase("etag");
            meta["etags"] = Json::object();
            meta["etags"][options.primary_url] = "\"a\"";
            write_text(meta_path, meta.dump());
        }

        FakeTransport legacy_transport;
        bool saw_legacy_tag = false;
        legacy_transport.handler = [&](const HttpRequest& req, std::stop_token) {
            if (req.url == options.primary_url) {
                if (has_header_key(req, "If-None-Match")) {
                    saw_legacy_tag = true;
                    return http_status(304);
                }
                return http_200(activity_body("REFRESHED"), "\"new\"");
            }
            return http_status(500);
        };
        StageActivitySource legacy(&legacy_transport, options, [&] { return clock.get(); });
        const auto kept = legacy.get("Official");
        REQUIRE(kept.available());
        CHECK(first_stage_value(kept.document) == "A");
        REQUIRE(legacy.refresh_once());
        CHECK(!saw_legacy_tag);
        CHECK(first_stage_value(legacy.get("Official").document) == "REFRESHED");
    }
}

TEST_CASE("StageActivitySource：损坏磁盘缓存、孤立 304 无条件自愈与写盘失败内存降级")
{
    TempDir tmp;
    const auto cache_dir = tmp.path / "cache" / "gui";
    write_text(cache_dir / "StageActivityV2.json", "{broken cache");

    FakeTransport transport;
    transport.handler = [](const HttpRequest&, std::stop_token) {
        return http_status(304); // 服务端异常对无缓存请求回 304 → 客户端重试后得 200
    };
    {
        StageActivitySource source(&transport, make_options(cache_dir));
        // get() 首次冷启动调用主 URL 收到孤立 304 → 主 URL 无条件重试仍为 304 → 备 URL 收到 304 → 再无条件…仍无 200 时失败。
        // 此处专门验证自愈序列中发出了不带 If-None-Match 的请求且不崩溃。
        const auto none = source.get("Official");
        CHECK(!none.available());
        CHECK(none.source == "none");
        CHECK(none.fetched_at == std::nullopt);
        for (const auto& req : transport.snapshot_requests()) {
            CHECK(!has_header_key(req, "If-None-Match"));
        }
    }

    // 孤立 304 后同 URL 第二次返回 200：验证 round=1 无条件自愈成功。
    write_text(cache_dir / "StageActivityV2.json", "{still broken");
    int attempts = 0;
    transport.handler = [&](const HttpRequest&, std::stop_token) {
        if (++attempts == 1) {
            return http_status(304);
        }
        return http_200(activity_body("SELF-HEAL"));
    };
    {
        StageActivitySource source(&transport, make_options(cache_dir));
        const auto healed = source.get("Official");
        REQUIRE(healed.available());
        CHECK(first_stage_value(healed.document) == "SELF-HEAL");
        CHECK(attempts == 2);
    }

    // 缓存目录父路径被普通文件占据 → 原子写盘失败但内存仍可用。
    TempDir tmp2;
    write_text(tmp2.path / "blocked", "file");
    auto blocked_options = make_options(tmp2.path / "blocked" / "gui");
    FakeTransport net_transport;
    net_transport.handler = [](const HttpRequest&, std::stop_token) {
        return http_200(activity_body("MEMORY-ONLY"), "\"mem-etag\"");
    };
    StageActivitySource mem_source(&net_transport, blocked_options);
    const auto memory_view = mem_source.get("Official");
    REQUIRE(memory_view.available());
    CHECK(first_stage_value(memory_view.document) == "MEMORY-ONLY");
}

TEST_CASE("StageActivitySource：并发冷启动单飞、后台慢刷新不阻塞 GET 与停机取消")
{
    SUBCASE("并发冷启动只发一次请求且共享结果")
    {
        TempDir tmp;
        AtomicClock clock;
        FakeTransport transport;
        Gate gate;
        transport.handler = [&](const HttpRequest&, std::stop_token stop) {
            if (!gate.wait(stop)) {
                return HttpResponse { };
            }
            return http_200(activity_body("COALESCED"), "\"c1\"");
        };
        StageActivitySource source(&transport, make_options(tmp.path / "gui"), [&] { return clock.get(); });
        std::vector<maaweb::webui::resources::ActivityDataView> results(8);
        std::vector<std::jthread> threads;
        for (int i = 0; i < 8; ++i) {
            threads.emplace_back([&, i] { results[i] = source.get("Official"); });
        }
        REQUIRE(eventually_true([&] { return gate.has_entered(); }));
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        CHECK(transport.calls.load() == 1);
        gate.open();
        for (auto& t : threads) {
            t.join();
        }
        for (const auto& view : results) {
            REQUIRE(view.available());
            CHECK(first_stage_value(view.document) == "COALESCED");
        }
        CHECK(transport.calls.load() == 1);
    }

    SUBCASE("陈旧缓存 GET 立即返回，后台慢刷新期间并发请求仍单飞")
    {
        TempDir tmp;
        AtomicClock clock;
        FakeTransport transport;
        transport.handler = [](const HttpRequest&, std::stop_token) {
            return http_200(activity_body("INITIAL"), "\"init\"");
        };
        StageActivitySource source(&transport, make_options(tmp.path / "gui"), [&] { return clock.get(); });
        REQUIRE(source.get("Official").available());
        source.start();

        Gate gate;
        std::atomic<bool> first_bg { true };
        transport.handler = [&](const HttpRequest&, std::stop_token stop) {
            if (first_bg.exchange(false)) {
                if (!gate.wait(stop)) {
                    HttpResponse cancelled;
                    cancelled.error_kind = HttpError::Cancelled;
                    return cancelled;
                }
            }
            return http_200(activity_body("BG-UPDATED"), "\"bg\"");
        };
        clock.add(13LL * 60 * 60 * 1000);
        const auto start = std::chrono::steady_clock::now();
        const auto stale = source.get("Official");
        const auto elapsed = std::chrono::steady_clock::now() - start;
        CHECK(stale.available());
        CHECK(stale.stale == true);
        CHECK(elapsed < std::chrono::milliseconds(500));
        REQUIRE(eventually_true([&] { return gate.has_entered(); }));

        CHECK(source.get("Official").stale == true);
        CHECK(source.get("Official").stale == true);
        CHECK(transport.calls.load() == 2); // 初次 1 + 后台在途 1

        gate.open();
        REQUIRE(eventually_true([&] {
            const auto v = source.get("Official");
            return v.available() && !v.stale && first_stage_value(v.document) == "BG-UPDATED";
        }));
        source.stop();
    }

    SUBCASE("stop 取消阻塞中的冷启动传输并及时返回")
    {
        TempDir tmp;
        FakeTransport transport;
        Gate gate;
        std::atomic<bool> cancelled { false };
        transport.handler = [&](const HttpRequest&, std::stop_token stop) {
            if (!gate.wait(stop, &cancelled)) {
                HttpResponse res;
                res.error_kind = HttpError::Cancelled;
                return res;
            }
            return http_200(activity_body("NEVER"));
        };
        StageActivitySource source(&transport, make_options(tmp.path / "gui"));
        std::jthread reader([&] { (void)source.get("Official"); });
        REQUIRE(eventually_true([&] { return gate.has_entered(); }));
        const auto t0 = std::chrono::steady_clock::now();
        source.stop();
        const auto elapsed = std::chrono::steady_clock::now() - t0;
        reader.join(); // 不手动 open gate：验证 stop_token 自身即可唤醒传输
        CHECK(cancelled.load());
        CHECK(elapsed < std::chrono::milliseconds(1000));
    }

    SUBCASE("后台在途传输在 stop 时被取消并 join")
    {
        TempDir tmp;
        AtomicClock clock;
        FakeTransport transport;
        transport.handler = [](const HttpRequest&, std::stop_token) {
            return http_200(activity_body("WARM"), "\"warm\"");
        };
        StageActivitySource source(&transport, make_options(tmp.path / "gui"), [&] { return clock.get(); });
        REQUIRE(source.get("Official").available());
        source.start();

        Gate gate;
        std::atomic<bool> cancelled { false };
        transport.handler = [&](const HttpRequest&, std::stop_token stop) {
            (void)gate.wait(stop, &cancelled);
            HttpResponse res;
            res.error_kind = HttpError::Cancelled;
            return res;
        };
        clock.add(13LL * 60 * 60 * 1000);
        (void)source.get("Official");
        REQUIRE(eventually_true([&] { return gate.has_entered(); }));
        source.stop();
        CHECK(cancelled.load());
    }
}

TEST_CASE("StageActivitySource：跨鹰历 04:00 日界触发 stale，与 12h TTL 独立")
{
    TempDir tmp;
    AtomicClock clock;
    // 2026-12-28 03:30 CST（周一换日前半小时）= 2026-12-27 19:30 UTC
    clock.value = 1'798'399'800'000LL;
    CHECK(maaweb::webui::resources::yj_day_index(clock.get(), "Official")
        == maaweb::webui::resources::yj_day_index(clock.get() + 3600'000LL, "Official") - 1);

    FakeTransport transport;
    transport.handler = [](const HttpRequest&, std::stop_token) {
        return http_200(activity_body("DAY"), "\"day-etag\"");
    };
    auto options = make_options(tmp.path / "gui");
    options.ttl = std::chrono::hours(48); // 排除 12h TTL 干扰
    StageActivitySource source(&transport, options, [&] { return clock.get(); });
    REQUIRE(source.get("Official").available());
    CHECK(source.get("Official").stale == false);

    clock.add(60LL * 60 * 1000); // 到 04:30 CST，已过鹰历 04:00 换日但仅过 1 小时
    const auto crossed = source.get("Official");
    CHECK(crossed.stale == true);

    // 304 更新 fetched_at 后按新时间重算鹰历日，恢复 fresh。
    transport.handler = [](const HttpRequest&, std::stop_token) { return http_status(304); };
    REQUIRE(source.refresh_once());
    CHECK(source.get("Official").stale == false);
}

TEST_CASE("StageActivitySource：真实 CurlHttpClient 回环验证主备、ETag 304、超时与大小上限")
{
    LoopbackServer server;
    std::atomic<int> primary_calls { 0 };
    std::atomic<int> fallback_calls { 0 };
    std::mutex header_mutex;
    std::string last_fallback_etag;
    const std::string body = activity_body("LOOPBACK");

    server.server.Get("/primary", [&](const httplib::Request&, httplib::Response& res) {
        primary_calls.fetch_add(1);
        res.status = 500;
        res.set_content("server error", "text/plain");
    });
    server.server.Get("/fallback", [&](const httplib::Request& req, httplib::Response& res) {
        fallback_calls.fetch_add(1);
        const std::string etag = req.get_header_value("If-None-Match");
        {
            std::lock_guard lock(header_mutex);
            last_fallback_etag = etag;
        }
        if (etag == "\"loop-etag\"") {
            res.status = 304;
            return;
        }
        res.set_header("ETag", "\"loop-etag\"");
        res.set_content(body, "application/json");
    });
    server.server.Get("/big", [](const httplib::Request&, httplib::Response& res) {
        res.set_content(std::string(8192, 'x'), "application/json");
    });
    server.start();

    const std::string base = "http://127.0.0.1:" + std::to_string(server.port);
    maaweb::webui::net::CurlHttpClient curl;
    AtomicClock clock;

    TempDir tmp;
    auto options = make_options(tmp.path / "cache");
    options.primary_url = base + "/primary";
    options.fallback_url = base + "/fallback";
    options.use_environment_proxy = false;
    options.connect_timeout_ms = 1000;
    options.background_total_timeout_ms = 2000;
    options.initial_sync_budget = std::chrono::milliseconds(3000);

    StageActivitySource source(&curl, options, [&] { return clock.get(); });
    const auto first = source.get("Official");
    REQUIRE(first.available());
    CHECK(first.source == "network");
    CHECK(primary_calls.load() == 1);
    CHECK(fallback_calls.load() == 1);

    clock.add(13LL * 60 * 60 * 1000);
    REQUIRE(source.refresh_once());
    CHECK(primary_calls.load() == 2);
    CHECK(fallback_calls.load() == 2);
    {
        std::lock_guard lock(header_mutex);
        CHECK(last_fallback_etag == "\"loop-etag\"");
    }
    const auto after = source.get("Official");
    CHECK(after.stale == false);
    CHECK(after.source == "cache");

    TempDir tmp_big;
    auto big_options = options;
    big_options.cache_dir = tmp_big.path / "cache";
    big_options.primary_url = base + "/big";
    big_options.fallback_url.clear();
    big_options.max_response_bytes = 512;
    StageActivitySource big_source(&curl, big_options, [&] { return clock.get(); });
    CHECK(big_source.refresh_once() == false);
    const auto big_view = big_source.get("Official");
    CHECK(!big_view.available()); // 512 字节超限截断被拒绝且处于失败冷却期
    CHECK(!std::filesystem::exists(big_options.cache_dir / "StageActivityV2.json"));
}
