#pragma once

namespace maaweb::webui::http {

// Debug 构建专用免鉴权开关（环境变量 MAAWEB_DEBUG_NO_AUTH 严格等于 "1"）。
// 非 Debug 构建（定义 NDEBUG）恒返回 false；HttpServer 构造时快照一次，
// 仅影响 /api 与 /ws 的 token 校验，不改变配置与 token 的生成/保存。
bool debug_auth_bypass_enabled();

} // namespace maaweb::webui::http
