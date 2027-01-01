#include "resources/stage_catalog.h"
#include "resources/activity_source.h"

#include "util/file_io.h"
#include "util/path_encoding.h"

#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <limits>
#include <mutex>
#include <unordered_set>
#include <utility>
#include <vector>

namespace maaweb::webui::resources {
namespace {
    using Json = nlohmann::json;
    namespace fs = std::filesystem;

    constexpr std::array<std::string_view, 5> kResourceAutoPrefixes { "CE", "LS", "CA", "AP", "SK" };
    constexpr std::int64_t kDayMs = 86'400'000;

    struct PermanentStage {
        const char* value;
        const char* group;
        std::vector<int> open_days; // ISO 1..7（1=Mon），空 = 每天开放
        const char* label_key; // nullptr → JSON null
        const char* tip_key; // nullptr → JSON null
        bool hidden;
    };

    // 对齐 MaaWpfGui StageManager.AddPermanentStages；常驻骨架在前，隐藏项置末尾。
    // OF-1 / OF-F3 为常驻活动关，归入 side_story 并标 hidden，由前端默认隐藏。
    const std::vector<PermanentStage>& permanent_stages()
    {
        static const std::vector<PermanentStage> stages = [] {
            std::vector<PermanentStage> list {
                { "1-7", "main", { }, "TaskQueue.Stage.1-7", nullptr, false },
                { "R8-11", "main", { }, nullptr, nullptr, false },
                { "12-17-HARD", "main", { }, nullptr, nullptr, false },
                { "CE", "resource", { 2, 4, 6, 7 }, "TaskQueue.Stage.CE", "TaskQueue.Stage.CE.Tip", false },
                { "AP", "resource", { 1, 4, 6, 7 }, "TaskQueue.Stage.AP", "TaskQueue.Stage.AP.Tip", false },
                { "CA", "resource", { 2, 3, 5, 7 }, "TaskQueue.Stage.CA", "TaskQueue.Stage.CA.Tip", false },
                { "LS", "resource", { }, "TaskQueue.Stage.LS", "TaskQueue.Stage.LS.Tip", false },
                { "SK", "resource", { 1, 3, 5, 6 }, "TaskQueue.Stage.SK", "TaskQueue.Stage.SK.Tip", false },
                { "PR-A-1", "chip", { 1, 4, 5, 7 }, "TaskQueue.Stage.PR-A-1", "TaskQueue.Stage.PR-A.Tip", false },
                { "PR-A-2", "chip", { 1, 4, 5, 7 }, "TaskQueue.Stage.PR-A-2", nullptr, false },
                { "PR-B-1", "chip", { 1, 2, 5, 6 }, "TaskQueue.Stage.PR-B-1", "TaskQueue.Stage.PR-B.Tip", false },
                { "PR-B-2", "chip", { 1, 2, 5, 6 }, "TaskQueue.Stage.PR-B-2", nullptr, false },
                { "PR-C-1", "chip", { 3, 4, 6, 7 }, "TaskQueue.Stage.PR-C-1", "TaskQueue.Stage.PR-C.Tip", false },
                { "PR-C-2", "chip", { 3, 4, 6, 7 }, "TaskQueue.Stage.PR-C-2", nullptr, false },
                { "PR-D-1", "chip", { 2, 3, 6, 7 }, "TaskQueue.Stage.PR-D-1", "TaskQueue.Stage.PR-D.Tip", false },
                { "PR-D-2", "chip", { 2, 3, 6, 7 }, "TaskQueue.Stage.PR-D-2", nullptr, false },
                { "Annihilation", "annihilation", { }, "TaskQueue.Annihilation.Mode", nullptr, false },
                { "OF-1", "side_story", { }, nullptr, nullptr, true },
                { "OF-F3", "side_story", { }, nullptr, nullptr, true },
            };
            return list;
        }();
        return stages;
    }

    std::string upper_ascii(std::string_view text)
    {
        std::string out(text);
        for (char& c : out) {
            if (c >= 'a' && c <= 'z') {
                c = static_cast<char>(c - 'a' + 'A');
            }
        }
        return out;
    }

    const char* client_server(std::string_view client_type)
    {
        if (client_type == "txwy") {
            return "ZH_TW";
        }
        if (client_type == "YoStarEN") {
            return "US";
        }
        if (client_type == "YoStarJP") {
            return "JP";
        }
        if (client_type == "YoStarKR") {
            return "KR";
        }
        return "CN"; // Official / Bilibili / 未知回落
    }

    std::int64_t system_now_ms()
    {
        return std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch())
            .count();
    }

    Json json_or_null(const char* str)
    {
        return str == nullptr ? Json(nullptr) : Json(str);
    }

    const StageFileMeta* pick_exact(const StageCodeEntries& entries)
    {
        if (entries.normal) {
            return &*entries.normal;
        }
        return entries.tough ? &*entries.tough : nullptr;
    }

    // 返回 {stage_id, ap_cost}：精确 code 优先普通行；无精确行且以 -HARD 结尾时去后缀取磨难行。
    std::pair<Json, Json> meta_fields(const StageFileData& data, std::string_view value)
    {
        const std::string key = upper_ascii(value);
        const StageFileMeta* meta = nullptr;
        const auto it = data.by_code.find(key);
        if (it != data.by_code.end()) {
            meta = pick_exact(it->second);
        } else if (key.size() > 5 && key.compare(key.size() - 5, 5, "-HARD") == 0) {
            const auto bit = data.by_code.find(key.substr(0, key.size() - 5));
            if (bit != data.by_code.end()) {
                const auto& entries = bit->second;
                meta = entries.tough ? &*entries.tough : (entries.normal ? &*entries.normal : nullptr);
            }
        }
        if (meta == nullptr) {
            return { nullptr, nullptr };
        }
        Json stage_id = meta->stage_id.empty() ? Json(nullptr) : Json(meta->stage_id);
        Json ap_cost = meta->ap_cost.has_value() ? Json(*meta->ap_cost) : Json(nullptr);
        return { std::move(stage_id), std::move(ap_cost) };
    }

    Json build_snapshot(std::int64_t now_ms, const std::string& client_type,
        const StageFileData& data, const ActivityDataView& activity)
    {
        const std::string effective_client = client_type.empty() ? "Official" : client_type;
        const char* const server = client_server(effective_client);
        const int day_of_week = yj_day_of_week(now_ms, effective_client);
        const ActivityClientSection* section = activity.document
            ? activity.document->find_section(effective_client)
            : nullptr;

        std::string_view resource_collection_status;
        Json resource_collection = nullptr;
        if (section != nullptr && section->resource_collection.has_value()) {
            const auto& rc = *section->resource_collection;
            resource_collection_status = activity_status(rc, now_ms);
            resource_collection = {
                { "tip", rc.tip },
                { "start_at", rc.start_at_ms },
                { "expire_at", rc.expire_at_ms },
                { "status", resource_collection_status },
            };
        }

        Json rows = Json::array();
        std::unordered_set<std::string> seen_values;
        for (const auto& spec : permanent_stages()) {
            const std::string_view group = spec.group;
            const bool open_today = spec.open_days.empty()
                || std::ranges::find(spec.open_days, day_of_week) != spec.open_days.end();
            // WPF：资源/芯片本关联 resourceCollection，开放时不受星期限制；其余常驻项不关联。
            const bool resource_all_open = (group == "resource" || group == "chip")
                && resource_collection_status == "open";
            auto [stage_id, ap_cost] = meta_fields(data, spec.value);
            seen_values.emplace(spec.value);
            rows.push_back({
                { "value", spec.value },
                { "display", spec.value },
                { "label_key", json_or_null(spec.label_key) },
                { "group", spec.group },
                { "stage_id", std::move(stage_id) },
                { "ap_cost", std::move(ap_cost) },
                { "open_days", spec.open_days },
                { "activity_id", nullptr },
                { "status", (open_today || resource_all_open) ? "open" : "closed_today" },
                { "hidden", spec.hidden },
                { "tip_key", json_or_null(spec.tip_key) },
                { "drop", nullptr },
            });
        }

        Json activities = Json::array();
        if (section != nullptr) {
            for (const auto& group : section->side_stories) {
                const std::string_view status = activity_status(group.activity, now_ms);
                activities.push_back({
                    { "id", group.id },
                    { "stage_name", group.activity.stage_name },
                    { "tip", group.activity.tip },
                    { "start_at", group.activity.start_at_ms },
                    { "expire_at", group.activity.expire_at_ms },
                    { "status", status },
                });
                for (const auto& item : group.stages) {
                    // 同一 value 或撞常驻代号时按 API 顺序保留首条，避免 Fight.stage 候选重复。
                    if (!seen_values.insert(item.value).second) {
                        continue;
                    }
                    auto [stage_id, ap_cost] = meta_fields(data, item.value);
                    rows.push_back({
                        { "value", item.value },
                        { "display", item.display },
                        { "label_key", nullptr },
                        { "group", "side_story" },
                        { "stage_id", std::move(stage_id) },
                        { "ap_cost", std::move(ap_cost) },
                        { "open_days", Json::array() },
                        { "activity_id", group.id },
                        { "status", status },
                        { "hidden", false },
                        { "tip_key", nullptr },
                        { "drop", item.drop.has_value() ? Json(*item.drop) : Json(nullptr) },
                    });
                }
            }
        }

        return {
            { "now", now_ms },
            { "client_type", effective_client },
            { "server", server },
            { "day_of_week", day_of_week },
            { "activity_data",
                { { "available", activity.available() },
                    { "source", activity.source },
                    { "fetched_at", activity.fetched_at.has_value() ? Json(*activity.fetched_at) : Json(nullptr) },
                    { "stale", activity.stale } } },
            { "resource_collection", std::move(resource_collection) },
            { "activities", std::move(activities) },
            { "stages", std::move(rows) },
        };
    }
} // namespace

int client_utc_offset_hours(std::string_view client_type)
{
    if (client_type == "YoStarEN") {
        return -7;
    }
    if (client_type == "YoStarJP" || client_type == "YoStarKR") {
        return 9;
    }
    return 8; // Official / Bilibili / txwy / 未知
}

std::string migrate_legacy_resource_stage(std::string_view stage)
{
    if (stage == "CE-6") {
        return "CE";
    }
    if (stage == "LS-6") {
        return "LS";
    }
    if (stage == "CA-5") {
        return "CA";
    }
    if (stage == "AP-5") {
        return "AP";
    }
    if (stage == "SK-5") {
        return "SK";
    }
    return std::string(stage);
}

std::optional<StageFileData> parse_stages_json(std::string_view content)
{
    const Json doc = Json::parse(content.begin(), content.end(), nullptr, false);
    if (!doc.is_array()) {
        return std::nullopt;
    }

    StageFileData result;
    for (const auto& item : doc) {
        if (!item.is_object()) {
            continue;
        }
        const auto code_it = item.find("code");
        if (code_it == item.end() || !code_it->is_string()) {
            continue;
        }
        const std::string code = upper_ascii(code_it->get_ref<const std::string&>());
        if (code.empty()) {
            continue;
        }

        StageFileMeta meta;
        const auto id_it = item.find("stageId");
        if (id_it != item.end() && id_it->is_string()) {
            meta.stage_id = id_it->get_ref<const std::string&>();
        }
        const auto ap_it = item.find("apCost");
        if (ap_it != item.end() && ap_it->is_number_integer()
            && *ap_it >= std::numeric_limits<int>::min() && *ap_it <= std::numeric_limits<int>::max()) {
            meta.ap_cost = ap_it->get<int>();
        }

        auto& entries = result.by_code[code];
        if (!meta.stage_id.empty() && meta.stage_id.rfind("tough_", 0) == 0) {
            if (!entries.tough) {
                entries.tough = meta;
            }
        } else if (!entries.normal) {
            entries.normal = meta;
        }

        if (meta.ap_cost.has_value() && *meta.ap_cost > 0) {
            result.ap_costs[code] = *meta.ap_cost;
        }
    }

    // 无编号资源关合成最低消耗下界（WPF StageApCostHelper.Load 行为），不写入 by_code，
    // 保证 API 中通用 CE 等项的 stage_id/ap_cost 仍按 stages.json 原样为 null。
    for (const std::string_view prefix : kResourceAutoPrefixes) {
        if (result.ap_costs.contains(prefix)) {
            continue;
        }
        const std::string stage_prefix = std::string(prefix) + "-";
        std::optional<int> min_cost;
        for (const auto& [code, cost] : result.ap_costs) {
            if (code.rfind(stage_prefix, 0) == 0 && (!min_cost.has_value() || cost < *min_cost)) {
                min_cost = cost;
            }
        }
        if (min_cost.has_value()) {
            result.ap_costs[std::string(prefix)] = *min_cost;
        }
    }
    return result;
}

std::optional<int> lookup_ap_cost(const StageFileData& data, std::string_view stage)
{
    if (stage.empty()) {
        return std::nullopt;
    }
    std::string key = upper_ascii(stage);
    for (const std::string_view suffix : { std::string_view("-HARD"), std::string_view("-NORMAL") }) {
        if (key.size() > suffix.size() && key.compare(key.size() - suffix.size(), suffix.size(), suffix) == 0) {
            key.resize(key.size() - suffix.size());
        }
    }
    const auto it = data.ap_costs.find(key);
    return it == data.ap_costs.end() ? std::nullopt : std::optional<int>(it->second);
}

std::int64_t yj_day_index(std::int64_t now_ms, std::string_view client_type)
{
    const std::int64_t tz_ms = static_cast<std::int64_t>(client_utc_offset_hours(client_type)) * 3'600'000;
    const std::int64_t shifted = now_ms + tz_ms - std::int64_t { 4 } * 3'600'000;
    std::int64_t days = shifted / kDayMs;
    if (shifted % kDayMs < 0) {
        --days;
    }
    return days;
}

int yj_day_of_week(std::int64_t now_ms, std::string_view client_type)
{
    const std::int64_t days = yj_day_index(now_ms, client_type);
    // 1970-01-01（epoch day 0）为周四（ISO 4）。
    return static_cast<int>(((days + 3) % 7 + 7) % 7) + 1;
}

struct StageCatalog::Impl {
    fs::path root;
    std::function<std::string()> client_type;
    std::function<std::int64_t()> now_ms;
    StageActivitySource* activity_source;
    std::mutex mutex;
    StageFileData data;
    util::FileFingerprint stages_fp { };
    std::optional<std::string> version_marker;
    bool checked = false;

    Impl(fs::path dir, std::function<std::string()> ct, std::function<std::int64_t()> clock,
        StageActivitySource* source)
        : root(std::move(dir))
        , client_type(std::move(ct))
        , now_ms(clock ? std::move(clock) : std::function<std::int64_t()>(system_now_ms))
        , activity_source(source)
    {
    }

    // 调用方须持有 mutex。
    void refresh()
    {
        if (root.empty()) {
            checked = true;
            data = StageFileData { };
            return;
        }
        const fs::path stages_path = root / "stages.json";
        const fs::path version_path = root / "version.json";
        const util::FileFingerprint next_stages = util::fingerprint_of(stages_path);
        // version.json 是资源更新提交标记，内容很小且同尺寸快速重写时 mtime 可能不变，
        // 因此按内容而非指纹比较；stages.json 仍用指纹兜底手工替换。
        auto next_version = util::read_file_bytes(version_path, util::kDefaultMaxJsonBytes);
        if (checked && next_stages == stages_fp && next_version == version_marker) {
            return;
        }
        stages_fp = next_stages;
        version_marker = std::move(next_version);
        checked = true;

        if (!next_stages.exists) {
            data = StageFileData { };
            spdlog::warn("stages.json 不存在，关卡元数据降级为空: {}", util::path_to_utf8(stages_path));
            return;
        }
        const auto content = util::read_file_bytes(stages_path, util::kDefaultMaxJsonBytes);
        auto parsed = content.has_value() ? parse_stages_json(*content) : std::nullopt;
        if (!parsed.has_value()) {
            // 保留上一份有效内存数据（若有）并告警；不覆盖磁盘文件。
            spdlog::warn("stages.json 解析失败（顶层非数组或损坏），沿用已有内存数据: {}",
                util::path_to_utf8(stages_path));
            return;
        }
        data = std::move(*parsed);
        spdlog::info("stages.json 已加载 {} 条关卡 code", data.by_code.size());
    }
};

StageCatalog::StageCatalog(fs::path resource_dir,
    std::function<std::string()> client_type, std::function<std::int64_t()> now_ms,
    StageActivitySource* activity_source)
    : impl_(std::make_unique<Impl>(std::move(resource_dir), std::move(client_type), std::move(now_ms),
          activity_source))
{
}

StageCatalog::~StageCatalog() = default;

Json StageCatalog::snapshot()
{
    const std::string client = impl_->client_type ? impl_->client_type() : "Official";
    const std::int64_t now = impl_->now_ms();
    // 活动源首次拉取可能短暂阻塞网络，必须在 stages.json 缓存锁外调用。
    const ActivityDataView activity = impl_->activity_source != nullptr
        ? impl_->activity_source->get(client)
        : ActivityDataView { };
    std::lock_guard lock(impl_->mutex);
    impl_->refresh();
    return build_snapshot(now, client, impl_->data, activity);
}

std::optional<int> StageCatalog::ap_cost_for(std::string_view stage)
{
    std::lock_guard lock(impl_->mutex);
    impl_->refresh();
    return lookup_ap_cost(impl_->data, stage);
}

} // namespace maaweb::webui::resources
