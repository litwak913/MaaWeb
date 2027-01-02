#pragma once

#include <cstdint>
#include <string_view>

#include <nlohmann/json.hpp>

namespace maaweb::webui::schedule {

enum class RecordPeriod {
    Day,
    Month,
    IsoWeek,
};

// 绿票、黄票的购买目标在参数派生和清除商店记录时使用同一份列表。
inline constexpr const char* kGreenTicketTargets[] = {
    "green_ticket_floor1",
    "green_ticket_floor2_headhunting_permit",
    "green_ticket_floor2_recruitment_permit",
};
inline constexpr const char* kYellowTicketTargets[] = {
    "yellow_ticket_headhunting_permit",
    "yellow_ticket_module_data_block",
};

nlohmann::json make_record(RecordPeriod period, std::int64_t at_ms, std::string_view client_type);

// at_ms 仅供展示和审计。按游戏历键比较，缺失、非法或客户端不匹配均视为未完成。
bool record_due(const nlohmann::json& record, RecordPeriod period,
    std::int64_t now_ms, std::string_view client_type);

// 仅管理 Mall / Award 自己的 records，未登记任务与其它 GUI 扩展原样保留。
const nlohmann::json& task_records(const nlohmann::json& entry);
bool patch_task_records(nlohmann::json& entry, const nlohmann::json& patch, std::string_view client_type);
void clear_task_records(nlohmann::json& queue);

// 普通保存按同下标、同类型继承。结构编辑可指定原下标，null 表示新建或复制。
// 来源必须互异、存在且类型相同，否则拒绝整次更新。
bool merge_task_records(nlohmann::json& queue, const nlohmann::json& stored,
    const nlohmann::json* source_indices = nullptr);

} // namespace maaweb::webui::schedule
