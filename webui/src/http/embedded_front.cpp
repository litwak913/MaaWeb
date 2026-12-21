#include "http/embedded_front.h"

#include "http/mime_types.h"

#ifdef MAAWEB_FRONT_EMBEDDED
#include <cmrc/cmrc.hpp>

// cmrc 声明必须在全局命名空间
CMRC_DECLARE(maaweb_front);
#endif

#ifdef MAAWEB_FRONT_EMBEDDED

namespace {

cmrc::embedded_filesystem& front_fs()
{
    static cmrc::embedded_filesystem fs = cmrc::maaweb_front::get_filesystem();
    return fs;
}

std::size_t count_files(const cmrc::embedded_filesystem& fs, const std::string& dir)
{
    std::size_t count = 0;
    for (const auto& entry : fs.iterate_directory(dir)) {
        const std::string child = dir.empty() ? entry.filename() : dir + "/" + entry.filename();
        if (entry.is_directory()) {
            count += count_files(fs, child);
        } else {
            ++count;
        }
    }
    return count;
}

// SPA fallback 判定（Q4a 同语义）：扩展名只认最后一段
bool has_extension(std::string_view path)
{
    const auto slash = path.rfind('/');
    const auto dot = path.rfind('.');
    return dot != std::string_view::npos && (slash == std::string_view::npos || dot > slash);
}

} // namespace

namespace maaweb::webui::http {

bool embedded_available()
{
    return true;
}

std::size_t embedded_file_count()
{
    static const std::size_t count = count_files(front_fs(), "");
    return count;
}

std::optional<EmbeddedFile> embedded_open(std::string_view path)
{
    while (!path.empty() && path.front() == '/') {
        path.remove_prefix(1);
    }
    if (path.empty()) {
        return std::nullopt;
    }
    const std::string key(path);
    cmrc::embedded_filesystem& fs = front_fs();
    if (!fs.is_file(key)) {
        return std::nullopt;
    }
    // is_file 已把守，open 不会抛 no_such_file
    const cmrc::file file = fs.open(key);
    EmbeddedFile result;
    result.content = std::string_view(file.begin(), file.size());
    result.mime = mime_type_for(key);
    result.immutable = key.rfind("assets/", 0) == 0;
    return result;
}

std::optional<EmbeddedFile> embedded_resolve(std::string_view request_path)
{
    if (const auto file = embedded_open(request_path)) {
        return file;
    }
    if (has_extension(request_path)) {
        return std::nullopt;
    }
    return embedded_open("index.html");
}

} // namespace maaweb::webui::http

#else // 未嵌入构建：恒空实现，daemon 据此走目录搜索链（Q3b/Q14a）

namespace maaweb::webui::http {

bool embedded_available()
{
    return false;
}

std::size_t embedded_file_count()
{
    return 0;
}

std::optional<EmbeddedFile> embedded_open(std::string_view)
{
    return std::nullopt;
}

std::optional<EmbeddedFile> embedded_resolve(std::string_view)
{
    return std::nullopt;
}

} // namespace maaweb::webui::http

#endif
