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

    // 直接调用 HttpTransport 拉取 StageActivityV2，主备共用一份原子写入的正文。
    // 读盘时仅采信大小和哈希均与正文匹配的元数据。只向正文来源 URL 发送关联的
    // ETag，收到 304 时须确认本次请求带有该条件头且标签仍匹配当前正文。
    class StageActivitySource {
    public:
        StageActivitySource(net::HttpTransport* transport, ActivitySourceOptions options,
            std::function<std::int64_t()> now_ms = { });
        ~StageActivitySource();

        StageActivitySource(const StageActivitySource&) = delete;
        StageActivitySource& operator=(const StageActivitySource&) = delete;

        // 幂等启动单个 worker。未启动时 get() 仍可读盘和同步首拉。
        void start();
        // 请求取消在途发送，唤醒等待者并等待 worker 退出。
        void stop();

        // 无正文时同步首拉一次，主备共享 initial_sync_budget。仅此时并发读者可能等待，
        // 每次 wait_for(initial_sync_budget + 500 ms) 后复核状态。等待未传停止令牌，
        // stop() 置 stopping 并通知所有等待者。
        // 有正文时立即返回，过期则请求后台刷新。后台刷新期间不等待，无正文时
        // available() 为 false。冷却期内不预约刷新，到期后由后续 get() 按需触发补拉。
        ActivityDataView get(std::string_view client_type);

        // 测试/工具主动刷新，忽略冷却。已有刷新在途时用停止令牌等待，不另起一轮。
        bool refresh_once();

    private:
        struct Impl;
        std::unique_ptr<Impl> impl_;
    };

} // namespace resources
} // namespace maaweb::webui
