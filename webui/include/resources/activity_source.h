#pragma once

#include <nlohmann/json.hpp>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

namespace maaweb::webui {

namespace net {
    class HttpTransport;
}

namespace resources {

    inline constexpr std::string_view kStageActivityPrimaryUrl
        = "https://api.maa.plus/MaaAssistantArknights/api/gui/StageActivityV2.json";
    inline constexpr std::string_view kStageActivityFallbackUrl
        = "https://api2.maa.plus/MaaAssistantArknights/api/gui/StageActivityV2.json";

    // 活动窗口（epoch ms）；now <= start 为 upcoming，now >= expire 为 expired。
    struct ActivityWindow {
        std::string tip;
        std::string stage_name;
        std::int64_t start_at_ms = 0;
        std::int64_t expire_at_ms = 0;
    };

    std::string_view activity_status(const ActivityWindow& window, std::int64_t now_ms);

    struct ActivityStageItem {
        std::string display;
        std::string value;
        std::optional<std::string> drop;
        std::string minimum_required; // 关级优先，缺失时回落组级；首版仅保留不过滤。
    };

    struct ActivityGroup {
        std::string id;
        std::string minimum_required;
        ActivityWindow activity;
        std::vector<ActivityStageItem> stages;
    };

    struct ActivityClientSection {
        std::optional<ActivityWindow> resource_collection;
        std::vector<ActivityGroup> side_stories;
        // 保留原始 miniGame 节点供 017 复用同一份解析与缓存，本切片不消费。
        nlohmann::ordered_json mini_game = nlohmann::ordered_json(nullptr);
    };

    // StageActivityV2 全量客户端分节的解析结果（Bilibili 在查询时映射到 Official）。
    struct StageActivityDocument {
        std::map<std::string, ActivityClientSection, std::less<>> sections;

        const ActivityClientSection* find_section(std::string_view client_type) const;
    };

    // 纯解析：根必须是对象且至少含一个已知客户端对象分节；非法单组/单条跳过。
    std::optional<StageActivityDocument> parse_stage_activity(std::string_view content,
        std::string* error = nullptr);

    // 供 StageCatalog 使用的活动数据视图与新鲜度信息。
    struct ActivityDataView {
        std::shared_ptr<const StageActivityDocument> document;
        std::string source = "none"; // network | cache | none
        std::optional<std::int64_t> fetched_at;
        bool stale = false;

        bool available() const { return document != nullptr; }
    };

    struct ActivitySourceOptions {
        // cache/gui 目录；正文固定为其中的 StageActivityV2.json。
        std::filesystem::path cache_dir;
        std::string primary_url = std::string(kStageActivityPrimaryUrl);
        std::string fallback_url = std::string(kStageActivityFallbackUrl);
        std::chrono::milliseconds ttl { std::chrono::hours(12) };
        std::chrono::milliseconds initial_sync_budget { std::chrono::milliseconds(4000) };
        int connect_timeout_ms = 2000;
        int background_total_timeout_ms = 5000;
        std::chrono::milliseconds retry_cooldown { std::chrono::milliseconds(60'000) };
        std::size_t max_response_bytes = std::size_t { 1024 } * 1024;
        bool use_environment_proxy = true;
    };

    // StageActivityV2 单一拉取/缓存来源：同步直连 HttpTransport（不进 HttpQueue），
    // 自带 ETag（仅关联当前正文的来源 URL）、主备切换、原子缓存写盘与单 worker 后台刷新。
    // 非线程安全问题由内部锁保证。
    class StageActivitySource {
    public:
        StageActivitySource(net::HttpTransport* transport, ActivitySourceOptions options,
            std::function<std::int64_t()> now_ms = { });
        ~StageActivitySource();

        StageActivitySource(const StageActivitySource&) = delete;
        StageActivitySource& operator=(const StageActivitySource&) = delete;

        // 启动后台刷新 worker（幂等）；不调用 start() 时 get() 仅做读盘/冷启动同步首拉，不触发后台刷新。
        void start();
        void stop();

        // 读取当前客户端活动快照：有缓存立即返回并按需排入后台刷新；
        // 无缓存首次允许一次有界同步拉取（并发读者合并等待），后台刷新在途时不等待，
        // 无正文直接返回 available:false。失败冷却到期后由后续访问触发一次补拉。
        ActivityDataView get(std::string_view client_type);

        // 同步执行一次主备刷新周期（测试/工具可直接调用；与首次同步、后台刷新共用单飞状态）。
        bool refresh_once();

    private:
        struct Impl;
        std::unique_ptr<Impl> impl_;
    };

} // namespace resources
} // namespace maaweb::webui
