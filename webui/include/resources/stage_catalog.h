#pragma once

#include "schedule/game_calendar.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include <nlohmann/json_fwd.hpp>

namespace maaweb::webui::resources {

class StageActivitySource;

// 兼容原关卡目录的游戏历接口。
using schedule::client_utc_offset_hours;
using schedule::yj_day_index;
using schedule::yj_day_of_week;

// 对齐 MaaWpfGui ResourceStageMigrationConverter：仅映射 5 个无编号顶关旧代号，
// 区分大小写精确匹配，其余输入原样返回（纯函数，不修改配置）。
std::string migrate_legacy_resource_stage(std::string_view stage);

// stages.json 单条元数据；stage_id 缺失时为空串，ap_cost 为文件原值（可为 0）。
struct StageFileMeta {
    std::string stage_id;
    std::optional<int> ap_cost;
};

// 同一 code 的普通 / 磨难（stageId 以 tough_ 开头）条目；同类别多条保留首条。
struct StageCodeEntries {
    std::optional<StageFileMeta> normal;
    std::optional<StageFileMeta> tough;
};

// stages.json 解析结果。键均为 ASCII 大写 code；std::less<> 支持 string_view 异构查找。
struct StageFileData {
    std::map<std::string, StageCodeEntries, std::less<>> by_code;
    // 对齐 WPF StageApCostHelper：仅收录 apCost > 0，并合成 CE/LS/CA/AP/SK 最低消耗下界。
    std::map<std::string, int, std::less<>> ap_costs;
};

// 纯解析：顶层为 JSON 数组时返回解析结果（非法条目逐条跳过）；解析失败或非数组返回 nullopt。
std::optional<StageFileData> parse_stages_json(std::string_view content);

// 对齐 WPF StageApCostHelper.GetApCost 的纯查询：大小写不敏感、去末尾 -Hard/-Normal，
// 未编号 CE/LS/CA/AP/SK 命中合成下界，查不到返回 nullopt。
std::optional<int> lookup_ap_cost(const StageFileData& data, std::string_view stage);

class StageCatalog {
public:
    explicit StageCatalog(std::filesystem::path resource_dir,
        std::function<std::string()> client_type, std::function<std::int64_t()> now_ms = { },
        StageActivitySource* activity_source = nullptr);
    ~StageCatalog();

    StageCatalog(const StageCatalog&) = delete;
    StageCatalog& operator=(const StageCatalog&) = delete;

    nlohmann::json snapshot();
    std::optional<int> ap_cost_for(std::string_view stage);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace maaweb::webui::resources
