#pragma once

#include "core/asst_msg.h"

#include <functional>
#include <string>

#include <nlohmann/json.hpp>

namespace maaweb::webui::bus {

struct Event {
    std::string type;
    nlohmann::json payload;
};

// publish_raw 入队形态；drain 线程转换为 Event 或留痕/过滤。
struct RawEvent {
    core::AsstMsgId msg;
    std::string details;
};

enum class NormalizeKind {
    Event, // 成功归一化，可广播/落盘/通知监听者
    Internal, // 仅通知监听者；日志只能用 internal_log
    Filtered, // 有意过滤的事件，不广播不落盘
    Unmapped, // 映射表外 msg，仅落盘留痕
    Invalid, // 映射内但 JSON 无效，仅落盘留痕
};

struct NormalizeOutput {
    NormalizeKind kind = NormalizeKind::Filtered;
    Event event;
    nlohmann::json internal_log = nullptr;
};

using RawNormalizer = std::function<NormalizeOutput(const RawEvent&)>;

} // namespace maaweb::webui::bus
