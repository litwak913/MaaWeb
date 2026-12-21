#pragma once

#include <cstddef>
#include <optional>
#include <string_view>

namespace maaweb::webui::http {

// 嵌入式前端资源（D19）：发布构建（MAAWEB_EMBED_FRONT=ON）经 CMakeRC 把
// front/dist 编入本库。cmrc 细节（命名空间、异常语义）收敛于实现侧，
// http 层只消费本接口。未嵌入构建以下接口恒为空实现。
struct EmbeddedFile {
    // 指向库内静态字节的视图（请求期间有效；handler 内即用即弃）
    std::string_view content;
    std::string_view mime;
    // true = assets/* 下内容 hash 命名的长效资源（Cache-Control: immutable）
    bool immutable = false;
};

// 嵌入资源是否随本库构建（daemon 侧来源判定的依据）
bool embedded_available();

// 嵌入文件总数（启动日志来源描述用；未嵌入构建返回 0）
std::size_t embedded_file_count();

// 精确命中查找（"index.html"、"assets/x-<hash>.js"，前导 '/' 自动剥除）。
// 未命中返回 nullopt，不承担 SPA fallback。
std::optional<EmbeddedFile> embedded_open(std::string_view path);

// 请求路径解析（含 SPA fallback，Q4a 同语义）：无扩展名的未命中视为前端
// 路由回 index.html；带扩展名的未命中是真实资源缺失，返回 nullopt（404）。
std::optional<EmbeddedFile> embedded_resolve(std::string_view request_path);

} // namespace maaweb::webui::http
