#pragma once

#include <string_view>

namespace maaweb::webui::http {

// 请求路径 → Content-Type。静态资源服务共用（目录挂载走 httplib 内建表，
// 嵌入模式走本表）；未识别扩展一律 application/octet-stream。
std::string_view mime_type_for(std::string_view path);

// 末段是否带扩展名（SPA fallback 判定共用）："assets/app.js" → true，
// "settings" / "a.b/c" → false。
bool has_extension(std::string_view path);

} // namespace maaweb::webui::http
