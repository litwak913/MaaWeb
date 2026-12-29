#pragma once

#include <doctest/doctest.h>
#include <httplib.h>

#include <thread>

namespace maaweb::test {

struct LoopbackServer {
    httplib::Server server;
    const int port = server.bind_to_any_port("127.0.0.1");
    std::thread thread;

    ~LoopbackServer() { stop(); }

    void start()
    {
        REQUIRE(port > 0);
        thread = std::thread([this] { server.listen_after_bind(); });
        server.wait_until_ready();
    }

    void stop()
    {
        server.stop();
        if (thread.joinable())
            thread.join();
    }
};

} // namespace maaweb::test
