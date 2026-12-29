#pragma once

namespace maaweb::webui {

// webui 版本（MVP 无 tag 流程，发版时改这里）。
// 消费方：GET /api/status 的 webui_version 字段、出站 HTTP 默认 User-Agent。
inline constexpr const char* kWebUiVersion = "0.1.0";

} // namespace maaweb::webui
