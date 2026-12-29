#pragma once

#include "http/http_server.h"

#include <cstddef>
#include <string>
#include <string_view>

#include <nlohmann/json.hpp>

namespace maaweb::webui::tasks {
struct QueueControlError;
}

namespace maaweb::webui::http {

ApiReply json_reply(int status, nlohmann::json body);

// M3 统一错误体（Q10）：{"error":"<code>","params":{...}}，无参数时省略 params
ApiReply error_reply(int status, std::string_view code,
    nlohmann::json params = nlohmann::json::object());

ApiReply invalid_entry_reply(int status, std::size_t index,
    const std::string& field, const std::string& reason);

// 已存队列损坏 → 500，运行中更新冲突 → 409。
ApiReply queue_error_reply(const tasks::QueueControlError& error);

} // namespace maaweb::webui::http
