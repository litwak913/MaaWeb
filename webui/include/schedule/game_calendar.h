#pragma once

#include <bitset>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace maaweb::webui::schedule {

// 客户端对应的区服与固定 UTC 偏移，未知客户端按 Official（CN、UTC+8）处理。
std::string_view server_for_client_type(std::string_view client_type);
int client_utc_offset_hours(std::string_view client_type);

// now_ms 为 Unix 毫秒。鹰历按客户端时间 04:00 换日，日序号从 epoch 向下取整。
std::int64_t yj_day_index(std::int64_t now_ms, std::string_view client_type);
int yj_day_of_week(std::int64_t now_ms, std::string_view client_type); // ISO 1=周一..7=周日
std::string yj_date_key(std::int64_t now_ms, std::string_view client_type); // YYYY-MM-DD
std::string yj_week_key(std::int64_t now_ms, std::string_view client_type); // ISO 周年与周序号 YYYY-Www
std::string yj_month_key(std::int64_t now_ms, std::string_view client_type); // YYYY-MM
std::int64_t next_yj_day_ms(std::int64_t now_ms, std::string_view client_type); // 严格晚于 now_ms
std::int64_t next_yj_month_ms(std::int64_t now_ms, std::string_view client_type); // 下月首日 04:00

// daemon 本机墙钟，采用给定时刻的本地时区规则（含夏令时），与客户端无关。
std::string local_date(std::int64_t now_ms); // YYYY-MM-DD
int local_minute(std::int64_t now_ms); // 0..1439
int tz_offset_minutes(std::int64_t now_ms); // 本地时间减 UTC

// 严格晚于 now_ms 的下一次墙钟分钟命中。按实际时间线处理夏令时缺失和重复的分钟。
using LocalMinutes = std::bitset<24 * 60>;
std::optional<std::int64_t> next_local_minute_ms(std::int64_t now_ms, const LocalMinutes& minutes);

} // namespace maaweb::webui::schedule
