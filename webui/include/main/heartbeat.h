#pragma once

#include "bus/event_bus.h"

#include <chrono>
#include <thread>

namespace maaweb::webui {

// M1 联调心跳生产者（001 事件流 heartbeat 类型；Q3a：永久保留，
// 兼作 WS 应用层存活探测与前端 staleness 判断）。
// 独立线程，每 interval 经总线投递一条
//   {"type":"heartbeat","data":{"ts":<epoch 毫秒整数>}}（Q9）。
// 返回的 jthread 由调用方（daemon）持有；停机时 request_stop() + join()
// （stop_token + CV，即时退出不拖满一个周期）。
std::jthread start_heartbeat_producer(
    bus::EventBus& bus, std::chrono::milliseconds interval = std::chrono::milliseconds(1000));

} // namespace maaweb::webui
