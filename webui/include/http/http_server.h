#pragma once

#include "main/options.h"

#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include <nlohmann/json_fwd.hpp>

namespace maaweb::webui::http {

// 静态资源服务来源（D19 发布嵌入轮）：daemon 侧解析完毕（MAAWEB_FRONT_DIR
// 逃生口 > 嵌入 > 目录搜索链），http 层只消费不决策。
// Directory = static_dirs 搜索序（dev / 逃生口）；Embedded = cmrc 内存 FS
// （仅 MAAWEB_EMBED_FRONT=ON 构建产物存在，见 http/embedded_front.h）。
enum class StaticSource {
    Directory,
    Embedded,
};

// 端点钩子的通用响应形态（Q10a 模式，M2 起 status / connect 复用）：
// http 层不感知任何业务模块，以字符串为界——JSON 解析/序列化与策略归 app 组合根闭包。
struct ConfigReply {
    int status = 200;
    std::string body; // 默认已序列化的 JSON 文本；截图成功时为 PNG 二进制
    std::string content_type = "application/json";
};

// HTTP/WS 服务装配参数（app 组合根组装；http 不依赖业务模块，只消费注入钩子）
struct HttpServerConfig {
    // 生效监听地址（Q4 三层优先级已由 daemon 侧解析完毕）
    ListenSpec listen;

    // 生效访问 token（三层优先级已在 daemon 侧合并；Q13a 守卫在 daemon 侧，
    // 此处只做校验不做来源决策）
    std::string token;

    // 静态资源服务来源（D19）：Directory 模式走 static_dirs 搜索序；
    // Embedded 模式忽略 static_dirs，由 catch-all 处理器直读内存 FS
    StaticSource static_source = StaticSource::Directory;

    // 静态目录搜索序（Q3b：可执行文件同目录优先，开发回落源码树；
    // 全部未命中 = 仅 API 降级模式，warn 不拒启）
    std::vector<std::filesystem::path> static_dirs;

    // Q10a：config 端点钩子，daemon 装配注入（http 与 config 模块零耦合）。
    // 未设置 = 路由保持 501 占位（无配置装配的测试路径不受影响）。
    std::function<std::string()> get_config;
    std::function<ConfigReply(const std::string& body)> put_config;

    // M2：status / connect 端点钩子（与 config 同款注入模式；http 与 core 模块零耦合）。
    // 未设置 = status 静态占位（core_mode "none"，未落地能力如实上报）/
    // connect 保持 501 占位（测试路径不受影响）。
    std::function<ConfigReply()> get_status;
    std::function<ConfigReply(const std::string& body)> connect;
    // M3：start / stop / disconnect 端点钩子（未注入保持 501 占位）
    std::function<ConfigReply(const std::string& body)> start;
    std::function<ConfigReply()> stop;
    std::function<ConfigReply()> disconnect;

    // M4：优雅停机（POST /api/shutdown；未注入保持 501 占位）
    std::function<ConfigReply()> shutdown;

    // M3：tasks 端点钩子（与 config/status 同款注入模式；http 与 tasks 模块零耦合）。
    // 未设置 = 保持 501 占位（测试路径不受影响）。
    std::function<ConfigReply()> get_task_types;
    std::function<ConfigReply()> get_tasks;
    std::function<ConfigReply(const std::string& body)> put_tasks;
    // M3：运行中单条目改参（PUT /api/tasks/{index}/params；index 由路径解析）
    std::function<ConfigReply(std::size_t index, const std::string& body)> put_task_params;

    // M3：GET /api/screenshot（成功 image/png 二进制，错误 JSON；未注入保持 501）
    std::function<ConfigReply()> get_screenshot;

    // P2.0：GET /api/resources/recruit-tags（公招 Tag 词典；未注入保持 501）
    std::function<ConfigReply()> get_resource_recruit_tags;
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
    // 由 app 组合根以广播 sink 注入事件总线；未注入时无人调用。
    void broadcast_event(const std::string& type, const nlohmann::json& payload);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace maaweb::webui::http
