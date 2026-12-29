#pragma once

#include "core/asst_msg.h"

#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>

#include <nlohmann/json.hpp>

namespace maaweb::webui::tasks {
class TaskRunTracker;
}

namespace maaweb::webui::bus {

// 归一化后的通用事件（001 事件流：Event{type, payload}，与 broadcast_event 接缝对齐）
struct Event {
    std::string type;
    nlohmann::json payload;
};

// 待归一化 raw（publish_raw 入队形态；drain 线程转换为 Event 或留痕/过滤）
struct RawEvent {
    AsstMsgId msg;
    std::string details;
};

enum class NormalizeKind {
    Event, // 成功归一化，可广播/落盘/通知监听者
    Filtered, // 有意过滤的高频噪声，不广播不落盘
    Unmapped, // 映射表外 msg，仅落盘留痕
    Invalid, // 映射内但 JSON 无效，仅落盘留痕
};

struct NormalizeOutput {
    NormalizeKind kind = NormalizeKind::Filtered;
    Event event;
};

using NormalizerClock = std::function<std::int64_t()>;
using RawNormalizer = std::function<NormalizeOutput(const RawEvent&)>;

// daemon 归一化时钟默认实现：epoch 毫秒
std::int64_t system_now_ms();

// M3 事件归一化：core msg + 原始 details JSON → 稳定语义 WS 事件。
// drain 线程单线程调用；跟踪者状态更新与 completed 汇总补全在返回前完成，
// 保证广播出去的负载自包含且状态领先于快照读取。
class EventNormalizer {
public:
    explicit EventNormalizer(tasks::TaskRunTracker& tracker, NormalizerClock clock = system_now_ms);

    NormalizeOutput normalize(const RawEvent& raw);

private:
    tasks::TaskRunTracker& tracker_;
    NormalizerClock clock_;
    // SwitchTheme 按 taskid 暂存本次 OCR 选中的目标主题名（drain 线程单线程访问，链结束时清理）
    std::unordered_map<std::int64_t, std::string> switch_theme_targets_;
};

} // namespace maaweb::webui::bus
