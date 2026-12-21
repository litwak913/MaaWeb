#pragma once

#include "core/asst/AsstCaller.h"

#include <cstdint>
#include <string_view>

namespace maaweb::webui::core {

// vendored AsstCaller.h 的 AsstMsgId 是全局 typedef，此处重导出到 core 命名空间
// （本仓库统一以 core::AsstMsgId 引用，避免裸全局名）
using ::AsstMsgId;

// AsstMsg 数值常量副本（001：接口事实来源为 core 内部 src/MaaCore/Common/AsstMsg.h，
// 不随公开 AsstCaller.h 分发——MaaWpfGui / MaaMacGui 等前端均自带同款副本）。
// 段位稳定：0 起全局、10'000 起任务链、20'000 赞原子任务、30'000 起上报。
enum class AsstMsg : AsstMsgId {
    /* Global Info */
    InternalError = 0,
    InitFailed = 1,
    ConnectionInfo = 2,
    AllTasksCompleted = 3,
    AsyncCallInfo = 4,
    Destroyed = 5,
    /* TaskChain Info */
    TaskChainError = 10'000,
    TaskChainStart = 10'001,
    TaskChainCompleted = 10'002,
    TaskChainExtraInfo = 10'003,
    TaskChainStopped = 10'004,
    /* SubTask Info */
    SubTaskError = 20'000,
    SubTaskStart = 20'001,
    SubTaskCompleted = 20'002,
    SubTaskExtraInfo = 20'003,
    SubTaskStopped = 20'004,
    /* Web Request */
    ReportRequest = 30'000,
};

// 名称映射：events.log 留痕（unmapped msg）与调试日志用；未知值给 "Unknown"
constexpr std::string_view asst_msg_name(AsstMsg msg)
{
    switch (msg) {
    case AsstMsg::InternalError:
        return "InternalError";
    case AsstMsg::InitFailed:
        return "InitFailed";
    case AsstMsg::ConnectionInfo:
        return "ConnectionInfo";
    case AsstMsg::AllTasksCompleted:
        return "AllTasksCompleted";
    case AsstMsg::AsyncCallInfo:
        return "AsyncCallInfo";
    case AsstMsg::Destroyed:
        return "Destroyed";
    case AsstMsg::TaskChainError:
        return "TaskChainError";
    case AsstMsg::TaskChainStart:
        return "TaskChainStart";
    case AsstMsg::TaskChainCompleted:
        return "TaskChainCompleted";
    case AsstMsg::TaskChainExtraInfo:
        return "TaskChainExtraInfo";
    case AsstMsg::TaskChainStopped:
        return "TaskChainStopped";
    case AsstMsg::SubTaskError:
        return "SubTaskError";
    case AsstMsg::SubTaskStart:
        return "SubTaskStart";
    case AsstMsg::SubTaskCompleted:
        return "SubTaskCompleted";
    case AsstMsg::SubTaskExtraInfo:
        return "SubTaskExtraInfo";
    case AsstMsg::SubTaskStopped:
        return "SubTaskStopped";
    case AsstMsg::ReportRequest:
        return "ReportRequest";
    default:
        return "Unknown";
    }
}

} // namespace maaweb::webui::core
