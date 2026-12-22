#pragma once

#include <cstddef>
#include <deque>
#include <optional>
#include <string>

namespace maaweb::webui::http {

// WS 每连接有界发送队列（M3 背压策略）：日志类（subtask/heartbeat）可丢，
// 状态类（connection/async_call/task_chain/completed）可靠。
// - 满队列优先淘汰最旧的可丢帧（保持剩余帧顺序）
// - 无可丢帧且仍满 → 标记 close_requested（不静默丢状态帧），连接线程负责关闭
// 非线程安全，由 WsSession::mutex 保护。
class WsFrameQueue {
public:
    struct PushResult {
        bool accepted = false;
        bool dropped_oldest_droppable = false;
        bool close_requested = false;
    };

    explicit WsFrameQueue(std::size_t limit = 256);

    PushResult push(std::string frame, bool droppable);
    std::optional<std::string> pop();
    bool empty() const;
    std::size_t size() const;
    bool close_requested() const;
    std::size_t dropped_count() const;

private:
    struct Entry {
        std::string frame;
        bool droppable = false;
    };

    std::deque<Entry> entries_;
    std::size_t limit_;
    bool close_requested_ = false;
    std::size_t dropped_count_ = 0;
};

} // namespace maaweb::webui::http
