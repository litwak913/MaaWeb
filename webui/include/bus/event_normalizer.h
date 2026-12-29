#pragma once

#include "bus/event.h"

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>

namespace maaweb::webui::bus {

using NormalizerClock = std::function<std::int64_t()>;

// 仅观察 task_chain（除 extra）和 completed；扇出前可补全负载，返回 false 则过滤。
using TaskEventObserver = std::function<bool(std::string_view type, nlohmann::json& payload)>;

// daemon 归一化时钟默认实现：epoch 毫秒
std::int64_t system_now_ms();

// 由 EventBus 作为 RawNormalizer 持有，在 drain 线程串行调用。
class EventNormalizer {
public:
    explicit EventNormalizer(TaskEventObserver observe, NormalizerClock clock = system_now_ms);

    NormalizeOutput operator()(const RawEvent& raw);

private:
    TaskEventObserver observe_;
    NormalizerClock clock_;
    // SwitchTheme 按 taskid 暂存本次 OCR 选中的目标主题名（drain 线程单线程访问，链结束时清理）
    std::unordered_map<std::int64_t, std::string> switch_theme_targets_;
};

} // namespace maaweb::webui::bus
