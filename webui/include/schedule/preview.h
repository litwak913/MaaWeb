#pragma once

#include <cstdint>
#include <string_view>

#include <nlohmann/json_fwd.hpp>

namespace maaweb::webui::schedule {

// entries 为选区内的公开决策。游戏历和本机墙钟均使用评估时刻，不另取系统时间。
nlohmann::json preview(std::int64_t now_ms, std::string_view client_type, nlohmann::json entries);

} // namespace maaweb::webui::schedule
