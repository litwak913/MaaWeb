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

// 业务端点返回已序列化的响应，HttpServer 负责写入 HTTP 响应。
struct ApiReply {
    int status = 200;
    std::string body; // 默认已序列化的 JSON 文本；截图、头像成功时为 PNG 二进制
    std::string content_type = "application/json";
};

// HTTP/WS 服务装配参数（app 组合根组装；http 不依赖业务模块，只消费注入钩子）
struct HttpServerConfig {
    // 生效监听地址（由 daemon 按优先级合并）
    ListenSpec listen;

    // 生效访问 token（daemon 启动时检查非回环监听必须配置 token）
    std::string token;

    // 静态资源服务来源（D19）：Directory 模式走 static_dirs 搜索序；
    // Embedded 模式忽略 static_dirs，由 catch-all 处理器直读内存 FS
    StaticSource static_source = StaticSource::Directory;

    // 静态目录搜索序（可执行文件同目录优先，开发回落源码树；
    // 全部未命中 = 仅 API 降级模式，warn 不拒启）
    std::vector<std::filesystem::path> static_dirs;

    // 业务钩子由 DaemonApp 在启动前完整装配。
    std::function<ApiReply()> get_config;
    std::function<ApiReply(const std::string& body)> put_config;
    std::function<ApiReply()> get_status;
    std::function<ApiReply(const std::string& body)> connect;
    std::function<ApiReply(const std::string& mode, const std::string& index)> get_schedule_preview;
    std::function<ApiReply(const std::string& body)> start;
    std::function<ApiReply()> stop;
    std::function<ApiReply()> disconnect;
    std::function<ApiReply()> get_task_types;
    std::function<ApiReply()> get_tasks;
    std::function<ApiReply(const std::string& body)> put_tasks;
    std::function<ApiReply(std::size_t index, const std::string& body)> put_task_params;
    std::function<ApiReply()> get_screenshot;
    std::function<ApiReply()> get_resource_recruit_tags;
    std::function<ApiReply()> get_resource_operators;
    std::function<ApiReply(const std::string& id)> get_operator_avatar;
    std::function<ApiReply()> get_resource_items;
    std::function<ApiReply(const std::string& id)> get_item_icon;
    std::function<ApiReply()> get_resource_stages;
    std::function<ApiReply()> get_resource_infrast_plans;
    std::function<ApiReply(const std::string& id)> get_resource_infrast_plan;
    std::function<ApiReply(const std::string& body)> post_resource_infrast_plan;
    std::function<ApiReply()> get_recruit;
    std::function<ApiReply()> start_recruit;
    std::function<ApiReply()> get_operbox;
    std::function<ApiReply()> start_operbox;
    std::function<ApiReply()> get_depot;
    std::function<ApiReply()> start_depot;
    std::function<ApiReply(const std::string& body)> upload_copilot;
    std::function<ApiReply(const std::string& body)> start_copilot;

    // POST /api/shutdown 由 HttpServer 返回 202，延时 worker 只触发停机。
    std::function<void()> shutdown;
};

// cpp-httplib 封装：REST 路由表、静态挂载、/ws/events 升级、token 校验。
// pimpl 隔离 httplib 头，避免污染对外接口。
class HttpServer {
public:
    explicit HttpServer(HttpServerConfig config);
    ~HttpServer();

    HttpServer(const HttpServer&) = delete;
    HttpServer& operator=(const HttpServer&) = delete;

    // 同步绑定，失败返回 false；accept 循环进入专用线程。运行中重复调用直接返回 true。
    bool start();

    // 先逐个礼貌关闭 WS 连接，再 stop() 打断 accept 与阻塞读。
    void stop();

    // bus → WS 接缝：http 层独占 WS 帧序列化（{"type","data"} 外帧）。
    // 由 app 组合根以广播 sink 注入事件总线；未注入时无人调用。
    void broadcast_event(const std::string& type, const nlohmann::json& payload);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace maaweb::webui::http
