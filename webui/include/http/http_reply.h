#pragma once

#include "http/http_server.h"
#include "tasks/queue_control.h"

#include <cstddef>
#include <string>
#include <string_view>

#include <nlohmann/json.hpp>

namespace maaweb::webui::http {

ConfigReply json_reply(int status, nlohmann::json body);

// M3 统一错误体（Q10）：{"error":"<code>","params":{...}}，无参数时省略 params
ConfigReply error_reply(int status, std::string_view code,
    nlohmann::json params = nlohmann::json::object());

ConfigReply invalid_entry_reply(int status, std::size_t index,
    const std::string& field, const std::string& reason);

// 运行中队列控制错误 → 稳定错误码响应
ConfigReply queue_error_reply(int status, const tasks::QueueControlError& error);

} // namespace maaweb::webui::http
