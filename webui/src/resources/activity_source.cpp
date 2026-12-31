#include "resources/activity_source.h"
#include "resources/stage_catalog.h"

#include "net/http_client.h"
#include "util/file_io.h"
#include "util/path_encoding.h"

#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <stop_token>
#include <thread>
#include <utility>

namespace maaweb::webui::resources {
namespace {
    using Json = nlohmann::json;
    using OrderedJson = nlohmann::ordered_json;
    namespace fs = std::filesystem;

    constexpr std::array<std::string_view, 5> kClientSections {
        "Official",
        "YoStarJP",
        "YoStarKR",
        "YoStarEN",
        "txwy",
    };
    bool is_known_section(std::string_view key)
    {
        return std::ranges::find(kClientSections, key) != kClientSections.end();
    }

    std::string_view canonical_section_name(std::string_view client_type)
    {
        if (client_type == "Bilibili" || client_type.empty() || !is_known_section(client_type)) {
            return "Official";
        }
        return client_type;
    }

    std::string string_field(const OrderedJson& obj, const char* key)
    {
        const auto it = obj.find(key);
        if (it == obj.end() || !it->is_string()) {
            return { };
        }
        return it->get<std::string>();
    }

    const OrderedJson* find_alias(const OrderedJson& obj, const char* key, const char* lower_key)
    {
        if (!obj.is_object()) {
            return nullptr;
        }
        const auto it = obj.find(key);
        if (it != obj.end() && !it->is_null()) {
            return &*it;
        }
        if (lower_key != nullptr) {
            const auto lit = obj.find(lower_key);
            if (lit != obj.end() && !lit->is_null()) {
                return &*lit;
            }
        }
        return nullptr;
    }

    bool all_digits(std::string_view text)
    {
        return !text.empty() && std::ranges::all_of(text, [](char c) { return c >= '0' && c <= '9'; });
    }

    // 严格 yyyy/MM/dd HH:mm:ss + TimeZone 整数小时偏移 -> epoch ms。
    std::optional<std::int64_t> parse_local_time_ms(const OrderedJson& obj, const char* key)
    {
        const std::string text = string_field(obj, key);
        if (text.size() != 19 || text[4] != '/' || text[7] != '/' || text[10] != ' '
            || text[13] != ':' || text[16] != ':') {
            return std::nullopt;
        }
        if (!all_digits(std::string_view(text).substr(0, 4))
            || !all_digits(std::string_view(text).substr(5, 2))
            || !all_digits(std::string_view(text).substr(8, 2))
            || !all_digits(std::string_view(text).substr(11, 2))
            || !all_digits(std::string_view(text).substr(14, 2))
            || !all_digits(std::string_view(text).substr(17, 2))) {
            return std::nullopt;
        }

        const int year = std::stoi(text.substr(0, 4));
        const int month = std::stoi(text.substr(5, 2));
        const int day = std::stoi(text.substr(8, 2));
        const int hour = std::stoi(text.substr(11, 2));
        const int minute = std::stoi(text.substr(14, 2));
        const int second = std::stoi(text.substr(17, 2));
        const std::chrono::year_month_day ymd { std::chrono::year(year), std::chrono::month(month),
            std::chrono::day(day) };
        if (!ymd.ok() || hour > 23 || minute > 59 || second > 59) {
            return std::nullopt;
        }

        const auto tz_it = obj.find("TimeZone");
        if (tz_it == obj.end()) {
            return std::nullopt;
        }
        std::int64_t tz = 0;
        if (tz_it->is_number_unsigned()) {
            const auto value = tz_it->get<std::uint64_t>();
            if (value > 14) {
                return std::nullopt;
            }
            tz = static_cast<std::int64_t>(value);
        } else if (tz_it->is_number_integer()) {
            tz = tz_it->get<std::int64_t>();
            if (tz < -14 || tz > 14) {
                return std::nullopt;
            }
        } else {
            return std::nullopt;
        }

        const std::chrono::sys_days days(ymd);
        const auto seconds = days.time_since_epoch().count() * 86'400LL + hour * 3600LL
            + minute * 60LL + second - tz * 3600LL;
        return seconds * 1000LL;
    }

    std::optional<ActivityWindow> parse_window(const OrderedJson& token)
    {
        if (!token.is_object()) {
            return std::nullopt;
        }
        const auto start = parse_local_time_ms(token, "UtcStartTime");
        const auto expire = parse_local_time_ms(token, "UtcExpireTime");
        if (!start.has_value() || !expire.has_value()) {
            return std::nullopt;
        }
        return ActivityWindow { string_field(token, "Tip"), string_field(token, "StageName"),
            *start, *expire };
    }

    std::uint64_t fnv1a_64(std::string_view content)
    {
        std::uint64_t hash = 14695981039346656037ULL;
        for (const unsigned char c : content) {
            hash ^= c;
            hash *= 1099511628211ULL;
        }
        return hash;
    }

    std::string hash_hex(std::string_view content)
    {
        std::array<char, 16> buf { };
        const auto [ptr, ec] = std::to_chars(buf.data(), buf.data() + buf.size(), fnv1a_64(content), 16);
        return ec == std::errc() ? std::string(buf.data(), ptr) : std::string { };
    }

    std::optional<std::string> header_value(const net::HttpResponse& response, std::string_view name)
    {
        for (const auto& [key, value] : response.headers) {
            if (key == name) {
                return value;
            }
        }
        return std::nullopt;
    }
} // namespace

std::string_view activity_status(const ActivityWindow& window, std::int64_t now_ms)
{
    if (now_ms <= window.start_at_ms) {
        return "upcoming";
    }
    if (now_ms >= window.expire_at_ms) {
        return "expired";
    }
    return "open";
}

const ActivityClientSection* StageActivityDocument::find_section(std::string_view client_type) const
{
    const auto it = sections.find(canonical_section_name(client_type));
    return it == sections.end() ? nullptr : &it->second;
}

std::optional<StageActivityDocument> parse_stage_activity(std::string_view content, std::string* error)
{
    const auto fail = [&](const char* message) -> std::optional<StageActivityDocument> {
        if (error != nullptr) {
            *error = message;
        }
        return std::nullopt;
    };

    const OrderedJson root = OrderedJson::parse(content.begin(), content.end(), nullptr, false);
    if (root.is_discarded() || !root.is_object()) {
        return fail("StageActivityV2 顶层不是 JSON 对象");
    }

    StageActivityDocument result;
    for (const std::string_view section_name : kClientSections) {
        const auto section_it = root.find(std::string(section_name));
        if (section_it == root.end() || !section_it->is_object()) {
            continue;
        }
        const OrderedJson& raw_section = *section_it;
        ActivityClientSection section;

        const auto rc_it = raw_section.find("resourceCollection");
        if (rc_it != raw_section.end() && !rc_it->is_null()) {
            if (auto rc = parse_window(*rc_it)) {
                section.resource_collection = std::move(*rc);
            } else {
                spdlog::warn("StageActivityV2 {}.resourceCollection 时间格式非法，已忽略该活动",
                    section_name);
            }
        }

        if (const auto* side = find_alias(raw_section, "sideStoryStage", "sidestorystage");
            side != nullptr && side->is_object()) {
            for (const auto& entry : side->items()) {
                const std::string& group_id = entry.key();
                const OrderedJson& group_json = entry.value();
                if (group_id.empty() || !group_json.is_object()) {
                    spdlog::warn("StageActivityV2 {}.sideStoryStage 存在非法分组，已跳过", section_name);
                    continue;
                }
                const OrderedJson* activity_json = find_alias(group_json, "Activity", "activity");
                const auto window = activity_json == nullptr ? std::nullopt : parse_window(*activity_json);
                if (!window.has_value()) {
                    spdlog::warn("StageActivityV2 {}.sideStoryStage[{}] 活动时间非法，已跳过该组",
                        section_name, group_id);
                    continue;
                }

                ActivityGroup group;
                group.id = group_id;
                group.activity = *window;
                if (const OrderedJson* min_req = find_alias(group_json, "MinimumRequired", "minimumRequired");
                    min_req != nullptr && min_req->is_string()) {
                    group.minimum_required = min_req->get<std::string>();
                }

                const OrderedJson* stages = find_alias(group_json, "Stages", "stages");
                if (stages != nullptr && stages->is_array()) {
                    for (const auto& stage_json : *stages) {
                        if (!stage_json.is_object()) {
                            continue;
                        }
                        const std::string value = string_field(stage_json, "Value");
                        if (value.empty()) {
                            continue;
                        }
                        ActivityStageItem item;
                        item.value = value;
                        item.display = string_field(stage_json, "Display");
                        if (item.display.empty()) {
                            item.display = value;
                        }
                        const auto drop_it = stage_json.find("Drop");
                        if (drop_it != stage_json.end() && drop_it->is_string()) {
                            item.drop = drop_it->get<std::string>();
                        }
                        const OrderedJson* stage_min_req = find_alias(
                            stage_json, "MinimumRequired", "minimumRequired");
                        if (stage_min_req != nullptr && stage_min_req->is_string()) {
                            item.minimum_required = stage_min_req->get<std::string>();
                        } else {
                            item.minimum_required = group.minimum_required;
                        }
                        group.stages.push_back(std::move(item));
                    }
                }
                section.side_stories.push_back(std::move(group));
            }
        }

        const auto mini_it = raw_section.find("miniGame");
        if (mini_it != raw_section.end()) {
            section.mini_game = *mini_it;
        }
        result.sections.emplace(std::string(section_name), std::move(section));
    }

    if (result.sections.empty()) {
        return fail("StageActivityV2 不含任何已知客户端对象分节");
    }
    return result;
}

struct StageActivitySource::Impl {
    net::HttpTransport* transport;
    ActivitySourceOptions options;
    std::function<std::int64_t()> now_ms;

    fs::path body_path;
    fs::path meta_path;

    mutable std::mutex mutex;
    std::condition_variable_any cv;
    std::stop_source stop_source;
    std::jthread worker;

    enum class RefreshState {
        Idle,
        InitialSync,
        Background,
    };

    bool disk_loaded = false;
    bool worker_started = false;
    bool stopping = false;
    RefreshState refresh_state = RefreshState::Idle;
    bool refresh_requested = false;
    bool initial_sync_done = false;

    std::shared_ptr<const StageActivityDocument> doc;
    std::string source = "none";
    std::optional<std::int64_t> fetched_at;
    std::string body_url;
    std::string body_etag;
    std::string current_body_hash;
    std::size_t current_body_size = 0;
    bool body_persisted = false;
    std::int64_t next_retry_after_ms = 0;

    Impl(net::HttpTransport* http_transport, ActivitySourceOptions opts,
        std::function<std::int64_t()> clock)
        : transport(http_transport)
        , options(std::move(opts))
        , now_ms(clock ? std::move(clock) : std::function<std::int64_t()>([] {
            return std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::system_clock::now().time_since_epoch())
                .count();
        }))
        , body_path(options.cache_dir / "StageActivityV2.json")
        , meta_path(options.cache_dir / "StageActivityV2.meta.json")
    {
    }

    ~Impl() { stop(); }

    bool is_stale_locked(std::int64_t now, std::string_view client_type) const
    {
        if (!doc || !fetched_at.has_value()) {
            return false;
        }
        if (now - *fetched_at >= options.ttl.count()) {
            return true;
        }
        return yj_day_index(now, client_type) != yj_day_index(*fetched_at, client_type);
    }

    ActivityDataView make_view_locked(std::int64_t now, std::string_view client_type) const
    {
        ActivityDataView view;
        view.document = doc;
        view.source = doc ? source : "none";
        view.fetched_at = doc ? fetched_at : std::nullopt;
        view.stale = doc ? is_stale_locked(now, client_type) : false;
        return view;
    }

    // 调用方持锁；文件约几十 KB，仅首次读取一次。
    void load_disk_locked()
    {
        disk_loaded = true;
        std::error_code ec;
        if (options.cache_dir.empty()) {
            return;
        }
        if (fs::is_regular_file(body_path, ec)) {
            std::error_code size_ec;
            if (fs::file_size(body_path, size_ec) > options.max_response_bytes || size_ec) {
                spdlog::warn("StageActivityV2 磁盘缓存超过大小限制，忽略");
                return;
            }
        }
        const std::string content
            = util::read_file_bytes(body_path, options.max_response_bytes).value_or("");
        if (content.empty()) {
            return;
        }
        auto parsed = parse_stage_activity(content);
        if (!parsed.has_value()) {
            spdlog::warn("StageActivityV2 磁盘缓存解析失败，忽略损坏文件并等待刷新: {}",
                util::path_to_utf8(body_path));
            return;
        }

        const std::string content_hash = hash_hex(content);
        std::optional<std::int64_t> meta_fetched_at;
        std::string meta_body_url;
        std::string meta_body_etag;
        const std::string meta_text
            = util::read_file_bytes(meta_path, options.max_response_bytes).value_or("");
        if (!meta_text.empty()) {
            const Json meta = Json::parse(meta_text.begin(), meta_text.end(), nullptr, false);
            if (meta.is_object()) {
                const auto size_it = meta.find("body_size");
                const auto hash_it = meta.find("hash");
                const bool hash_matches = hash_it != meta.end() && hash_it->is_string()
                    && hash_it->get<std::string>() == content_hash;
                bool size_matches = false;
                if (size_it != meta.end() && (size_it->is_number_unsigned() || size_it->is_number_integer())) {
                    size_matches = size_it->get<std::int64_t>() == static_cast<std::int64_t>(content.size());
                }
                if (hash_matches && size_matches) {
                    const auto fetched_it = meta.find("fetched_at");
                    if (fetched_it != meta.end() && fetched_it->is_number_integer()) {
                        meta_fetched_at = fetched_it->get<std::int64_t>();
                    }
                    // 仅采信与当前正文显式关联的单一来源标签；旧格式 etags 表无法证明归属，直接舍弃。
                    const auto url_it = meta.find("source_url");
                    if (url_it != meta.end() && url_it->is_string()) {
                        meta_body_url = url_it->get<std::string>();
                        const auto etag_it = meta.find("etag");
                        if (etag_it != meta.end() && etag_it->is_string()) {
                            meta_body_etag = etag_it->get<std::string>();
                        }
                    }
                }
            }
        }

        doc = std::make_shared<const StageActivityDocument>(std::move(*parsed));
        source = "cache";
        fetched_at = meta_fetched_at.has_value() ? meta_fetched_at : util::file_mtime_ms(body_path);
        body_url = std::move(meta_body_url);
        body_etag = std::move(meta_body_etag);
        current_body_hash = content_hash;
        current_body_size = content.size();
        body_persisted = true;
        spdlog::info("StageActivityV2 已从磁盘缓存加载: {}", util::path_to_utf8(body_path));
    }

    void write_meta(std::int64_t fetched_at_value, const std::string& source_url,
        const std::string& source_etag, std::size_t body_size, const std::string& body_hash)
    {
        if (options.cache_dir.empty()) {
            return;
        }
        Json meta = {
            { "fetched_at", fetched_at_value },
            { "body_size", body_size },
            { "hash", body_hash },
            { "source_url", source_url },
            { "etag", source_etag },
        };
        std::string error;
        if (!util::write_atomic_json(meta_path, meta, /*make_bak=*/false, error)) {
            spdlog::warn("StageActivityV2 元数据写盘失败（下次启动将忽略旧 ETag）: {}", error);
        }
    }

    void request_bg_locked(std::int64_t now)
    {
        if (transport == nullptr || !worker_started || stopping
            || refresh_state != RefreshState::Idle || now < next_retry_after_ms) {
            return;
        }
        refresh_requested = true;
        cv.notify_one();
    }

    bool run_cycle(std::stop_token stop, std::chrono::milliseconds shared_budget)
    {
        if (transport == nullptr || stop.stop_requested()) {
            return false;
        }

        std::string base_body_url;
        std::string base_body_etag;
        {
            std::lock_guard lock(mutex);
            base_body_url = body_url;
            base_body_etag = body_etag;
        }

        const auto steady_deadline = std::chrono::steady_clock::now() + shared_budget;
        const std::array<std::string, 2> urls { options.primary_url, options.fallback_url };

        bool budget_exhausted = false;
        for (const std::string& url : urls) {
            if (budget_exhausted) {
                break;
            }
            if (url.empty()) {
                continue;
            }
            for (int round = 0; round < 2; ++round) { // round=0 带 ETag；仅孤立 304 时 round=1 不带 ETag 重试
                if (stop.stop_requested()) {
                    return false;
                }
                int total_timeout = options.background_total_timeout_ms;
                if (shared_budget > std::chrono::milliseconds::zero()) {
                    const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(
                        steady_deadline - std::chrono::steady_clock::now())
                                               .count();
                    if (remaining <= 0) {
                        budget_exhausted = true;
                        break;
                    }
                    total_timeout = static_cast<int>(std::min<std::int64_t>(total_timeout, remaining));
                }
                const int connect_timeout = std::max(1, std::min(options.connect_timeout_ms, total_timeout));

                net::HttpRequest req;
                req.method = "GET";
                req.url = url;
                req.headers = { { "Accept", "application/json" } };
                const bool sent_etag = round == 0 && url == base_body_url && !base_body_etag.empty();
                if (sent_etag) {
                    req.headers.emplace_back("If-None-Match", base_body_etag);
                }
                req.connect_timeout_ms = connect_timeout;
                req.total_timeout_ms = total_timeout;
                req.max_response_bytes = options.max_response_bytes;
                req.follow_redirects = false;
                req.use_environment_proxy = options.use_environment_proxy;

                net::HttpResponse res;
                try {
                    res = transport->send(req, stop);
                } catch (const std::exception& e) {
                    spdlog::warn("StageActivityV2 请求异常: {}", e.what());
                    break;
                }

                if (res.transport_ok && res.status == 304) {
                    if (!sent_etag) {
                        if (round == 0) {
                            continue; // 未携带与当前正文匹配的条件头 → 无条件 GET 自愈
                        }
                        break;
                    }
                    std::string verified_url;
                    std::string verified_etag;
                    std::string body_hash;
                    std::size_t body_size = 0;
                    bool write_disk_meta = false;
                    bool usable = false;
                    const std::int64_t verified_at = now_ms();
                    {
                        std::lock_guard lock(mutex);
                        if (doc != nullptr && body_url == base_body_url && body_etag == base_body_etag) {
                            usable = true;
                            if (const auto tag = header_value(res, "etag"); tag.has_value() && !tag->empty()) {
                                body_etag = *tag;
                            }
                            fetched_at = verified_at;
                            source = "cache";
                            next_retry_after_ms = 0;
                            verified_url = body_url;
                            verified_etag = body_etag;
                            body_hash = current_body_hash;
                            body_size = current_body_size;
                            write_disk_meta = body_persisted && !body_hash.empty();
                        }
                    }
                    if (usable) {
                        if (write_disk_meta) {
                            write_meta(verified_at, verified_url, verified_etag, body_size, body_hash);
                        }
                        return true;
                    }
                    if (round == 0) {
                        continue;
                    }
                    break;
                }

                if (res.transport_ok && res.status == 200) {
                    if (res.body_truncated || res.body.empty()) {
                        spdlog::warn("StageActivityV2 200 响应为空或被截断，切换候选地址");
                        break;
                    }
                    std::string parse_error;
                    auto parsed = parse_stage_activity(res.body, &parse_error);
                    if (!parsed.has_value()) {
                        spdlog::warn("StageActivityV2 200 响应 JSON 校验失败（{}），切换候选地址", parse_error);
                        break;
                    }

                    const std::int64_t fetched = now_ms();
                    std::string new_etag;
                    if (const auto tag = header_value(res, "etag"); tag.has_value() && !tag->empty()) {
                        new_etag = *tag;
                    }
                    const std::string new_hash = hash_hex(res.body);
                    std::string write_error;
                    const bool disk_ok = options.cache_dir.empty()
                        ? false
                        : util::write_atomic_bytes(body_path, res.body, write_error);
                    if (!options.cache_dir.empty() && !disk_ok) {
                        spdlog::warn("StageActivityV2 正文缓存写盘失败（内存数据仍生效）: {}", write_error);
                    }

                    {
                        std::lock_guard lock(mutex);
                        doc = std::make_shared<const StageActivityDocument>(std::move(*parsed));
                        source = "network";
                        fetched_at = fetched;
                        body_url = url;
                        body_etag = new_etag;
                        current_body_hash = new_hash;
                        current_body_size = res.body.size();
                        body_persisted = disk_ok;
                        next_retry_after_ms = 0;
                    }
                    if (disk_ok) {
                        write_meta(fetched, url, new_etag, res.body.size(), new_hash);
                    }
                    spdlog::info("StageActivityV2 已从网络更新（携带 ETag={}）", sent_etag);
                    return true;
                }

                spdlog::debug("StageActivityV2 候选地址请求失败: transport_ok={} status={} kind={}",
                    res.transport_ok, res.status, static_cast<int>(res.error_kind));
                break; // 当前 URL 失败，切下一个候选 URL
            }
        }

        {
            std::lock_guard lock(mutex);
            if (!stop.stop_requested()) {
                next_retry_after_ms = now_ms() + options.retry_cooldown.count();
                if (doc != nullptr) {
                    source = "cache";
                }
            }
        }
        return false;
    }

    void run_worker(std::stop_token /*unused*/)
    {
        const std::stop_token stop = stop_source.get_token();
        while (!stop.stop_requested()) {
            {
                std::unique_lock lock(mutex);
                if (!cv.wait(lock, stop,
                        [this] { return stopping || (refresh_requested && refresh_state == RefreshState::Idle); })) {
                    return;
                }
                if (stopping || stop.stop_requested()) {
                    return;
                }
                refresh_requested = false;
                refresh_state = RefreshState::Background;
            }

            try {
                (void)run_cycle(stop, std::chrono::milliseconds { 0 });
            } catch (const std::exception& e) {
                spdlog::warn("StageActivityV2 后台刷新异常: {}", e.what());
            } catch (...) {
                spdlog::warn("StageActivityV2 后台刷新未知异常");
            }

            {
                std::lock_guard lock(mutex);
                refresh_state = RefreshState::Idle;
            }
            cv.notify_all();
        }
    }

    void start()
    {
        std::lock_guard lock(mutex);
        if (worker_started || stopping || transport == nullptr) {
            return;
        }
        worker_started = true;
        worker = std::jthread([this](std::stop_token st) { run_worker(st); });
    }

    void stop()
    {
        {
            std::lock_guard lock(mutex);
            if (stopping && !worker.joinable()) {
                return;
            }
            stopping = true;
            refresh_requested = false;
        }
        stop_source.request_stop();
        cv.notify_all();
        if (worker.joinable()) {
            worker.join();
        }
    }

    ActivityDataView get(std::string_view client_type)
    {
        const std::string client(client_type);
        std::unique_lock lock(mutex);
        if (!disk_loaded) {
            load_disk_locked();
        }

        for (;;) {
            const std::int64_t now = now_ms();
            if (doc != nullptr || transport == nullptr || stopping) {
                auto view = make_view_locked(now, client);
                if (view.stale) {
                    request_bg_locked(now);
                }
                return view;
            }

            if (refresh_state == RefreshState::Background) {
                // 后台刷新在途不阻塞读取，直接返回当前视图（无正文即不可用）
                return make_view_locked(now, client);
            }

            if (refresh_state == RefreshState::InitialSync) {
                // 仅首次同步允许并发读者合并等待同一在途请求
                cv.wait_for(lock, options.initial_sync_budget + std::chrono::milliseconds(500),
                    [this] { return refresh_state != RefreshState::InitialSync || stopping; });
                continue;
            }

            if (!initial_sync_done && now >= next_retry_after_ms) {
                initial_sync_done = true;
                refresh_state = RefreshState::InitialSync;
                lock.unlock();
                try {
                    (void)run_cycle(stop_source.get_token(), options.initial_sync_budget);
                } catch (const std::exception& e) {
                    spdlog::warn("StageActivityV2 首次拉取异常: {}", e.what());
                } catch (...) {
                    spdlog::warn("StageActivityV2 首次拉取未知异常");
                }
                lock.lock();
                refresh_state = RefreshState::Idle;
                cv.notify_all();
                continue;
            }

            // 冷启动已尝试过且仍在失败冷却期：尝试排入后台刷新并立即返回当前视图。
            request_bg_locked(now);
            return make_view_locked(now, client);
        }
    }

    bool refresh_once()
    {
        std::unique_lock lock(mutex);
        if (stopping || transport == nullptr) {
            return false;
        }
        if (!disk_loaded) {
            load_disk_locked();
        }
        if (refresh_state != RefreshState::Idle) {
            cv.wait(lock, stop_source.get_token(),
                [this] { return refresh_state == RefreshState::Idle || stopping; });
            return !stopping && doc != nullptr;
        }
        refresh_state = RefreshState::Background;
        initial_sync_done = true;
        lock.unlock();

        bool ok = false;
        try {
            ok = run_cycle(stop_source.get_token(), std::chrono::milliseconds { 0 });
        } catch (const std::exception& e) {
            spdlog::warn("StageActivityV2 同步刷新异常: {}", e.what());
        } catch (...) {
            spdlog::warn("StageActivityV2 同步刷新未知异常");
        }

        lock.lock();
        refresh_state = RefreshState::Idle;
        cv.notify_all();
        return ok;
    }
};

StageActivitySource::StageActivitySource(net::HttpTransport* transport,
    ActivitySourceOptions options, std::function<std::int64_t()> now_ms)
    : impl_(std::make_unique<Impl>(transport, std::move(options), std::move(now_ms)))
{
}

StageActivitySource::~StageActivitySource() = default;

void StageActivitySource::start()
{
    impl_->start();
}

void StageActivitySource::stop()
{
    impl_->stop();
}

ActivityDataView StageActivitySource::get(std::string_view client_type)
{
    return impl_->get(client_type);
}

bool StageActivitySource::refresh_once()
{
    return impl_->refresh_once();
}

} // namespace maaweb::webui::resources
