#include "http/debug_auth_bypass.h"
#include "http/http_server.h"

#include <doctest/doctest.h>
#include <httplib.h>

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <optional>
#include <string>

#ifndef _WIN32
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace {

using maaweb::webui::http::ApiReply;
using maaweb::webui::http::HttpServer;
using maaweb::webui::http::HttpServerConfig;

// 设置/恢复单个环境变量；value=nullptr 表示移除。
struct ScopedEnv {
    explicit ScopedEnv(const char* name)
        : name_(name)
    {
        if (const char* old = std::getenv(name)) {
            old_ = old;
        }
    }

    ~ScopedEnv()
    {
#ifdef _WIN32
        _putenv_s(name_.c_str(), old_.has_value() ? old_->c_str() : "");
#else
        if (old_.has_value()) {
            ::setenv(name_.c_str(), old_->c_str(), 1);
        } else {
            ::unsetenv(name_.c_str());
        }
#endif
    }

    void set(const char* value)
    {
#ifdef _WIN32
        _putenv_s(name_.c_str(), value != nullptr ? value : "");
#else
        if (value != nullptr) {
            ::setenv(name_.c_str(), value, 1);
        } else {
            ::unsetenv(name_.c_str());
        }
#endif
    }

    std::string name_;
    std::optional<std::string> old_;
};

int free_loopback_port()
{
    for (int attempt = 0; attempt < 10; ++attempt) {
        httplib::Server probe;
        const int port = probe.bind_to_any_port("127.0.0.1");
        if (port > 0) {
            probe.stop();
            return port;
        }
    }
    return 0;
}

std::unique_ptr<HttpServer> start_server(HttpServerConfig config, int& port)
{
    for (int attempt = 0; attempt < 10; ++attempt) {
        port = free_loopback_port();
        if (port <= 0) {
            continue;
        }
        config.listen.host = "127.0.0.1";
        config.listen.port = port;
        auto server = std::make_unique<HttpServer>(config);
        if (server->start()) {
            return server;
        }
    }
    port = 0;
    return nullptr;
}

#ifndef _WIN32
// 从指定本地地址（如 127.0.0.2）直连 127.0.0.1:port，只解析 HTTP 状态码。
int raw_get_status(const char* local_addr, int port, const char* path)
{
    const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        return -1;
    }
    sockaddr_in local {};
    local.sin_family = AF_INET;
    local.sin_port = 0;
    if (::inet_pton(AF_INET, local_addr, &local.sin_addr) != 1
        || ::bind(fd, reinterpret_cast<sockaddr*>(&local), sizeof(local)) != 0) {
        ::close(fd);
        return -1;
    }
    sockaddr_in remote {};
    remote.sin_family = AF_INET;
    remote.sin_port = htons(static_cast<std::uint16_t>(port));
    if (::inet_pton(AF_INET, "127.0.0.1", &remote.sin_addr) != 1
        || ::connect(fd, reinterpret_cast<sockaddr*>(&remote), sizeof(remote)) != 0) {
        ::close(fd);
        return -1;
    }
    const std::string request
        = std::string("GET ") + path + " HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n";
    std::size_t sent = 0;
    while (sent < request.size()) {
        const ssize_t n = ::send(fd, request.data() + sent, request.size() - sent, 0);
        if (n <= 0) {
            ::close(fd);
            return -1;
        }
        sent += static_cast<std::size_t>(n);
    }
    std::string response;
    char buffer[512];
    for (;;) {
        const ssize_t n = ::recv(fd, buffer, sizeof(buffer), 0);
        if (n <= 0) {
            break;
        }
        response.append(buffer, static_cast<std::size_t>(n));
    }
    ::close(fd);
    if (response.rfind("HTTP/1.", 0) != 0) {
        return -1;
    }
    const auto space = response.find(' ');
    return space == std::string::npos ? -1 : std::atoi(response.c_str() + space + 1);
}
#endif

} // namespace

TEST_CASE("debug_auth_bypass_enabled：仅 Debug 构建且环境变量严格等于 1 时开启")
{
    ScopedEnv env("MAAWEB_DEBUG_NO_AUTH");
    env.set(nullptr);
    CHECK_FALSE(maaweb::webui::http::debug_auth_bypass_enabled());
    for (const char* value : { "", "0", "true", "yes", " 1" }) {
        CAPTURE(value);
        env.set(value);
        CHECK_FALSE(maaweb::webui::http::debug_auth_bypass_enabled());
    }
    env.set("1");
#if defined(NDEBUG)
    CHECK_FALSE(maaweb::webui::http::debug_auth_bypass_enabled());
#else
    CHECK(maaweb::webui::http::debug_auth_bypass_enabled());
#endif
}

#ifndef _WIN32
TEST_CASE("HTTP 鉴权：非回环来源默认 401，Debug 下 MAAWEB_DEBUG_NO_AUTH=1 跳过 token 校验")
{
    ScopedEnv env("MAAWEB_DEBUG_NO_AUTH");
    env.set(nullptr);
    HttpServerConfig config;
    config.token = "token";
    config.get_status = [] { return ApiReply { 200, R"({"ok":true})" }; };

    int port = 0;
    {
        auto server = start_server(config, port);
        REQUIRE(server != nullptr);
        CHECK(raw_get_status("127.0.0.2", port, "/api/status") == 401);
    }

    env.set("1");
    port = 0;
    auto server = start_server(config, port);
    REQUIRE(server != nullptr);
#if defined(NDEBUG)
    // 非 Debug 构建即使设置了环境变量也忽略
    CHECK(raw_get_status("127.0.0.2", port, "/api/status") == 401);
#else
    CHECK(raw_get_status("127.0.0.2", port, "/api/status") == 200);
#endif
}
#endif
