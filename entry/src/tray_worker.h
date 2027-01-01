#pragma once

#include "desktop/shell.h"
#include "main/shell_target.h"

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <optional>
#include <thread>

namespace maaweb::entry {
class TrayWorker {
public:
    explicit TrayWorker(const webui::ShellTarget& target)
        : target_(target)
    {
    }

    desktop::TrayState state()
    {
        std::lock_guard lock(mutex_);
        if (!thread_.joinable())
            thread_ = std::jthread([this](const std::stop_token& stop) { run(stop); });
        auto result = state_;
        state_.start_error.clear();
        state_.stop_error.clear();
        return result;
    }

    void submit(bool start)
    {
        std::lock_guard lock(mutex_);
        if (!(start ? state_.can_start : state_.can_stop))
            return;
        state_.can_start = state_.can_stop = false;
        pending_ = start;
        wake_.notify_one();
    }

private:
    void run(const std::stop_token& stop)
    {
        using namespace std::chrono_literals;
        std::unique_lock lock(mutex_);
        while (!stop.stop_requested()) {
            if (pending_) {
                const bool start = *pending_;
                pending_.reset();
                lock.unlock();
                auto error = start ? webui::request_daemon_start(target_, stop) : webui::request_daemon_stop(target_, stop);
                lock.lock();
                if (stop.stop_requested())
                    break;
                (start ? state_.start_error : state_.stop_error) = std::move(error);
            }
            lock.unlock();
            auto queue = webui::probe_daemon(target_, 1000, stop).queue;
            lock.lock();
            // A click during a refresh takes priority over its stale result.
            if (pending_)
                continue;
            state_.can_start = queue == webui::QueueState::Idle;
            state_.can_stop = queue == webui::QueueState::Active;
            wake_.wait_for(lock, stop, 2s, [this] { return pending_.has_value(); });
        }
    }

    webui::ShellTarget target_;
    std::mutex mutex_;
    std::condition_variable_any wake_;
    std::optional<bool> pending_;
    desktop::TrayState state_;
    std::jthread thread_;
};
}
