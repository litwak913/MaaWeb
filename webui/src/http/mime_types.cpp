#include "http/mime_types.h"

#include <array>

namespace maaweb::webui::http {

namespace {

    struct ExtensionMime {
        std::string_view extension;
        std::string_view mime;
    };

    // Vite dist 实际产物 + 常见兜底；表内未列出的扩展回 application/octet-stream
    constexpr std::array<ExtensionMime, 16> kMimeTable { {
        { ".html", "text/html; charset=utf-8" },
        { ".js", "text/javascript; charset=utf-8" },
        { ".mjs", "text/javascript; charset=utf-8" },
        { ".css", "text/css; charset=utf-8" },
        { ".json", "application/json; charset=utf-8" },
        { ".svg", "image/svg+xml" },
        { ".png", "image/png" },
        { ".jpg", "image/jpeg" },
        { ".jpeg", "image/jpeg" },
        { ".gif", "image/gif" },
        { ".webp", "image/webp" },
        { ".ico", "image/x-icon" },
        { ".txt", "text/plain; charset=utf-8" },
        { ".xml", "application/xml; charset=utf-8" },
        { ".woff2", "font/woff2" },
        { ".wasm", "application/wasm" },
    } };

} // namespace

std::string_view mime_type_for(std::string_view path)
{
    // 扩展名只认最后一段（防 "assets/foo.svg" 之外的 "foo.bar/baz" 误判）
    const auto slash = path.rfind('/');
    const auto dot = path.rfind('.');
    if (dot == std::string_view::npos || (slash != std::string_view::npos && dot < slash)) {
        return "application/octet-stream";
    }
    const std::string_view extension = path.substr(dot);
    for (const auto& [known, mime] : kMimeTable) {
        if (extension == known) {
            return mime;
        }
    }
    return "application/octet-stream";
}

bool has_extension(std::string_view path)
{
    // 扩展名只认最后一段（防 "foo.bar/baz" 误判）
    const auto slash = path.rfind('/');
    const auto dot = path.rfind('.');
    return dot != std::string_view::npos && (slash == std::string_view::npos || dot > slash);
}

} // namespace maaweb::webui::http
