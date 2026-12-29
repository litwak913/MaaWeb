#include "main/heartbeat.h"

#include "bus/event_normalizer.h"

#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#include <condition_variable>
#include <mutex>

namespace maaweb::webui {

std::jthread start_heartbeat_producer(bus::EventBus& bus, std::chrono::milliseconds interval)
{
    return std::jthread([&bus, interval](std::stop_token stop) {
        // 局部 cv + stop_token 重载：request_stop() 即时唤醒，无需共享状态
        std::mutex mutex;
        std::condition_variable_any cv;
        std::unique_lock<std::mutex> lock(mutex);
        spdlog::debug("心跳生产者已启动: 间隔 {}ms", interval.count());
        for (;;) {
            bus.publish("heartbeat", nlohmann::json { { "ts", bus::system_now_ms() } });
            // 返回 true = 停机请求（谓词命中）；false = 超时，进入下一周期
            if (cv.wait_for(lock, stop, interval, [&stop] { return stop.stop_requested(); })) {
                spdlog::debug("心跳生产者已停止");
                return;
            }
        }
    });
}

} // namespace maaweb::webui
