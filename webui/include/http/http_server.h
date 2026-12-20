#pragma once

#include "main/options.h"

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include <nlohmann/json_fwd.hpp>

namespace maaweb::webui::http {

// HTTP/WS 服务装配参数（daemon.cpp 组装；Q8a：M1 不设独立 app 装配层）
struct HttpServerConfig {
    // 生效监听地址（Q4 三层优先级已由 daemon 侧解析完毕）
    ListenSpec listen;

    // 访问 token（Q5a：CLI --token；Q13a：非回环监听时必须非空，daemon 侧守卫，
    // 此处只做校验不做来源决策）
    std::string token;

    // 静态目录搜索序（Q3b：可执行文件同目录优先，开发回落源码树；
    // 全部未命中 = 仅 API 降级模式，warn 不拒启）
    std::vector<std::filesystem::path> static_dirs;
};

// cpp-httplib 封装：REST 路由表、静态挂载、/ws/events 升级、token 校验。
// pimpl 隔离 httplib 头，避免污染对外接口。
class HttpServer {
public:
    explicit HttpServer(HttpServerConfig config);
    ~HttpServer();

    HttpServer(const HttpServer&) = delete;
    HttpServer& operator=(const HttpServer&) = delete;

    // Q7a：bind 同步执行（绑定失败即结构化报错返回 false），
    // accept 循环进入专用线程。可重复调用不做保护，生命周期由 daemon 控制。
    bool start();

    // Q7a：先逐个礼貌关闭 WS 连接，再 stop() 打断 accept 与阻塞读。
    void stop();

    // bus → WS 接缝（Q1/Q9a）：http 层独占 WS 帧序列化（{"type","data"} 外帧）。
    // M1 装配期无生产者；事件总线条目落地后由 daemon 装配注入。
    void broadcast_event(const std::string& type, const nlohmann::json& payload);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace maaweb::webui::http
