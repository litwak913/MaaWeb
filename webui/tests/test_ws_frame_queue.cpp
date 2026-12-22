// M3 WS 每连接有界队列背压策略测试：日志可丢（淘汰最旧可丢帧）、状态帧必达、
// 状态帧塞满时关闭慢连接（不静默丢状态）。
#include "http/ws_frame_queue.h"

#include <doctest/doctest.h>

#include <string>

namespace {

namespace http = maaweb::webui::http;

} // namespace

TEST_CASE("WS 队列：满时淘汰最旧可丢帧，剩余顺序不变")
{
    http::WsFrameQueue queue { 3 };
    CHECK(queue.push("log1", true).accepted);
    CHECK(queue.push("state1", false).accepted);
    CHECK(queue.push("log2", true).accepted);
    REQUIRE(queue.size() == 3);

    const auto result = queue.push("log3", true);
    CHECK(result.accepted);
    CHECK(result.dropped_oldest_droppable);
    CHECK_FALSE(result.close_requested);
    CHECK(queue.dropped_count() == 1);
    CHECK(queue.size() == 3);

    CHECK(queue.pop() == "state1");
    CHECK(queue.pop() == "log2");
    CHECK(queue.pop() == "log3");
    CHECK_FALSE(queue.pop().has_value());
}

TEST_CASE("WS 队列：状态帧绝不静默丢弃，塞满且有日志时先丢日志")
{
    http::WsFrameQueue queue { 2 };
    CHECK(queue.push("state1", false).accepted);
    CHECK(queue.push("log1", true).accepted);

    const auto result = queue.push("state2", false);
    CHECK(result.accepted);
    CHECK(result.dropped_oldest_droppable);
    CHECK_FALSE(result.close_requested);

    CHECK(queue.pop() == "state1");
    CHECK(queue.pop() == "state2");
}

TEST_CASE("WS 队列：全是状态帧且已满时请求关闭慢连接")
{
    http::WsFrameQueue queue { 2 };
    CHECK(queue.push("state1", false).accepted);
    CHECK(queue.push("state2", false).accepted);
    CHECK_FALSE(queue.close_requested());

    const auto result = queue.push("state3", false);
    CHECK_FALSE(result.accepted);
    CHECK(result.close_requested);
    CHECK(queue.close_requested());
    CHECK(queue.size() == 2); // 既有状态帧保留
    CHECK(queue.pop() == "state1");
    CHECK(queue.pop() == "state2");

    const auto after_close = queue.push("log", true);
    CHECK_FALSE(after_close.accepted);
    CHECK(after_close.close_requested);
}
