#pragma once

#include "tasks/entry_decision.h"

namespace maaweb::webui::tasks {

// 信用商店和凭证兑换仅覆盖本轮参数，保留其它购物、奖励任务。
EntryDecision resolve_mall(const nlohmann::json& entry, const nlohmann::json& calendar);
EntryDecision resolve_award(const nlohmann::json& entry, const nlohmann::json& calendar);
bool has_award_purchase_params(const nlohmann::json& params);

} // namespace maaweb::webui::tasks
