#include "http/ws_frame_queue.h"

#include <algorithm>
#include <utility>

namespace maaweb::webui::http {

WsFrameQueue::WsFrameQueue(std::size_t limit)
    : limit_(limit == 0 ? 1 : limit)
{
}

WsFrameQueue::PushResult WsFrameQueue::push(std::string frame, bool droppable)
{
    PushResult result;
    if (close_requested_) {
        result.close_requested = true;
        return result;
    }

    if (entries_.size() >= limit_) {
        const auto oldest_droppable = std::find_if(
            entries_.begin(), entries_.end(), [](const Entry& entry) { return entry.droppable; });
        if (oldest_droppable != entries_.end()) {
            entries_.erase(oldest_droppable);
            ++dropped_count_;
            result.dropped_oldest_droppable = true;
        } else {
            // 慢连接连状态帧都塞满：不丢状态帧，关闭连接让客户端重连拉快照
            close_requested_ = true;
            result.close_requested = true;
            return result;
        }
    }

    entries_.push_back(Entry { std::move(frame), droppable });
    result.accepted = true;
    return result;
}

std::optional<std::string> WsFrameQueue::pop()
{
    if (entries_.empty()) {
        return std::nullopt;
    }
    std::string frame = std::move(entries_.front().frame);
    entries_.pop_front();
    return frame;
}

bool WsFrameQueue::empty() const
{
    return entries_.empty();
}

std::size_t WsFrameQueue::size() const
{
    return entries_.size();
}

bool WsFrameQueue::close_requested() const
{
    return close_requested_;
}

std::size_t WsFrameQueue::dropped_count() const
{
    return dropped_count_;
}

} // namespace maaweb::webui::http
