#include "http/http_server.h"

#include "http/debug_auth_bypass.h"
#include "http/embedded_front.h"
#include "http/http_reply.h"
#include "http/mime_types.h"
#include "http/token_equal.h"
#include "http/ws_frame_queue.h"
#include "util/file_io.h"
#include "util/path_encoding.h"

#include <httplib.h>
#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif
#include <atomic>
#include <charconv>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <ctime>
#include <exception>
#include <mutex>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace maaweb::webui::http {

namespace {

    // 每连接有界发送队列深度
    constexpr std::size_t kWsQueueLimit = 256;

    // WS read 超时 = 连接线程自排空的节奏上界
    constexpr time_t kWsDrainIntervalSec = 0;
    constexpr time_t kWsDrainIntervalUsec = static_cast<time_t>(100) * 1000;

    void respond(httplib::Response& res, ApiReply reply)
    {
        res.status = reply.status;
        res.set_content(std::move(reply.body), reply.content_type);
    }

    // 钩子由 Impl::config 持有，生命周期覆盖 server。
    auto api_handler(const auto& hook)
    {
        return [&hook](const httplib::Request& req, httplib::Response& res) {
            if constexpr (requires { hook(req.body); }) {
                respond(res, hook(req.body));
            } else {
                respond(res, hook());
            }
        };
    }

    // loopback 判定：按请求来源，不按监听地址
    bool is_loopback_peer(const std::string& remote_addr)
    {
        return remote_addr == "127.0.0.1" || remote_addr == "::1"
            || remote_addr == "::ffff:127.0.0.1";
    }

    // 丢帧告警数量级采样（1、10、100、1000…）：避免慢连接丢帧→日志 I/O→drain 更慢的正反馈
    bool should_log_drop_count(std::size_t count)
    {
        if (count == 0) {
            return false;
        }
        while (count % 10 == 0) {
            count /= 10;
        }
        return count == 1;
    }

} // namespace

struct HttpServer::Impl {
    // ---- WS 会话：连接线程即排空线程，有界队列按可丢性背压 ----
    struct WsSession {
        explicit WsSession(httplib::ws::WebSocket& socket)
            : ws(socket)
            , queue(kWsQueueLimit)
        {
        }

        httplib::ws::WebSocket& ws;
        std::uint64_t id = 0;
        std::mutex mutex;
        WsFrameQueue queue;

        // ws 是 httplib 连接 handler 的栈对象；close_mutex + ws_valid 保证锁外 close 期间
        // handler 不会退出析构 ws（否则快照后 handler 先注销退出会造成悬垂引用）。
        std::mutex close_mutex;
        bool ws_valid = true;
    };

    explicit Impl(HttpServerConfig cfg)
        : config(std::move(cfg))
        , debug_auth_bypass(debug_auth_bypass_enabled())
    {
    }

    ~Impl() { join_shutdown_worker(); }

    HttpServerConfig config;
    // 构造时快照：Debug 构建且 MAAWEB_DEBUG_NO_AUTH=1 时 /api 与 /ws 跳过 token 校验
    const bool debug_auth_bypass = false;

    httplib::Server server;
    std::thread accept_thread;
    std::atomic<bool> running { false };

    // 第一个命中的静态目录；空 = 全部未命中，仅 API 降级
    std::filesystem::path static_root;
    // SPA fallback 素材：空 = fallback 关闭；每次请求重读，
    // 避免 MAAWEB_FRONT_DIR 运行期替换前端后与根路径现读 index.html 版本错位
    std::filesystem::path index_path;

    std::mutex sessions_mutex;
    std::vector<std::shared_ptr<WsSession>> sessions;
    std::uint64_t next_session_id = 1;

    void configure();
    httplib::Server::HandlerResponse auth_filter(const httplib::Request& req, httplib::Response& res);
    void serve_embedded(const httplib::Request& req, httplib::Response& res);
    void handle_ws(httplib::ws::WebSocket& ws);
    void drain(WsSession& session);
    std::shared_ptr<WsSession> register_session(httplib::ws::WebSocket& ws);
    void unregister_session(const std::shared_ptr<WsSession>& session);

    // POST /api/shutdown：单 worker 延时触发 config.shutdown（先让 202 响应写回）。
    // 并发/重复请求去重只跑一次；stop()/析构取消未触发任务并 join worker，
    // 杜绝 detach 线程在 ShutdownSignal 等被捕获对象析构后醒来调用（第一批补充项）。
    std::mutex shutdown_mutex;
    std::condition_variable shutdown_cv;
    std::thread shutdown_thread;
    bool shutdown_scheduled = false;
    bool shutdown_cancelled = false;

    void schedule_shutdown()
    {
        std::lock_guard<std::mutex> lock(shutdown_mutex);
        if (shutdown_scheduled || shutdown_cancelled) {
            return;
        }
        shutdown_scheduled = true;
        shutdown_thread = std::thread([this] {
            {
                std::unique_lock<std::mutex> lock(shutdown_mutex);
                shutdown_cv.wait_for(lock, std::chrono::milliseconds(80),
                    [this] { return shutdown_cancelled; });
                if (shutdown_cancelled) {
                    return;
                }
            }
            // config 自构造后只读；stop() 会 join 本线程，回调期间 Impl 与捕获对象均存活
            config.shutdown();
        });
    }

    void join_shutdown_worker()
    {
        std::thread to_join;
        {
            std::lock_guard<std::mutex> lock(shutdown_mutex);
            shutdown_cancelled = true;
            shutdown_cv.notify_all();
            if (shutdown_thread.joinable()) {
                to_join = std::move(shutdown_thread);
            }
        }
        // join 时不持 shutdown_mutex（worker 退出前还会短暂取该锁）
        if (to_join.joinable()) {
            to_join.join();
        }
    }
};

// ---- 装配 ----

void HttpServer::Impl::configure()
{
    // 防护默认值（httplib 默认无超时，挂起连接会永久占用线程）
    server.set_read_timeout(5);
    server.set_write_timeout(10);
    server.set_payload_max_length(std::size_t { 8 } * 1024 * 1024);

    // 静态挂载（Directory 模式）：搜索序第一个命中者。
    // Embedded 模式不做目录挂载（httplib mount 只认文件系统，读不了 cmrc
    // 内存 FS），改由 configure 尾部的 catch-all 处理器服务（D19）
    if (config.static_source == StaticSource::Directory) {
        for (const auto& dir : config.static_dirs) {
            std::error_code ec;
            if (std::filesystem::is_directory(dir, ec)) {
                static_root = dir;
                break;
            }
        }
        if (static_root.empty()) {
            spdlog::warn("静态目录未找到（已搜索 {} 处），仅 API 模式", config.static_dirs.size());
        } else {
            // httplib 在 Windows 下按 UTF-8 把挂载目录转为宽串，必须传 UTF-8 而非 CP_ACP。
            if (!server.set_mount_point("/", util::path_to_utf8(static_root))) {
                spdlog::error("静态目录挂载失败（httplib 拒绝路径）: {}", util::path_to_utf8(static_root));
            }

            // SPA fallback 素材：dist 缺 index.html 属于残缺构建，只禁 fallback 不禁挂载
            std::error_code ec;
            const auto candidate = static_root / "index.html";
            const auto size = std::filesystem::file_size(candidate, ec);
            if (!ec && size > 0) {
                index_path = candidate;
            }
            if (index_path.empty()) {
                spdlog::warn("静态目录缺 index.html，SPA fallback 关闭（前端构建残缺？）");
            }
        }
    }

    // 鉴权：pre-routing 单点，覆盖 REST 与 WS 升级
    // （v0.71：routing() 先 pre_routing 后文件匹配；WS 升级前亦先过 pre_routing；
    //   静态 SPA 壳放开，见 auth_filter）
    server.set_pre_routing_handler(
        [this](const httplib::Request& req, httplib::Response& res) {
            return auth_filter(req, res);
        });

    // 错误兜底：status >= 400 时触发
    server.set_error_handler(
        [this](const httplib::Request& req, httplib::Response& res) -> httplib::Server::HandlerResponse {
            // 未知 API 路由 → 统一 JSON 404（已带体的错误原样放行）
            if (req.path.rfind("/api", 0) == 0) {
                if (res.body.empty() && res.status == httplib::StatusCode::PayloadTooLarge_413) {
                    std::string_view code = "payload_too_large";
                    if (req.path == "/api/copilot/upload") {
                        code = "copilot_too_large";
                    } else if (req.path == "/api/resources/infrast-plans") {
                        code = "infrast_plan_too_large";
                    }
                    respond(res, error_reply(413, code));
                } else if (res.body.empty()) {
                    respond(res, error_reply(404, "not_found"));
                }
                return httplib::Server::HandlerResponse::Unhandled;
            }
            // SPA fallback：仅处理静态 GET 的 404，排除 /api、/ws 和鉴权失败响应。
            // 带扩展名的未命中资源（.js/.css 等）不 fallback，返回原 404——
            // 否则缺失 JS 会以 text/html 200 返回，触发浏览器模块 MIME 拒绝
            if (req.method == "GET" && res.status == httplib::StatusCode::NotFound_404
                && !index_path.empty() && req.path.rfind("/ws", 0) != 0
                && !has_extension(req.path)) {
                auto html = util::read_file_bytes(index_path, util::kDefaultMaxJsonBytes);
                if (html && !html->empty()) {
                    res.status = httplib::StatusCode::OK_200;
                    res.set_content(std::move(*html), "text/html; charset=utf-8");
                    return httplib::Server::HandlerResponse::Handled;
                }
                spdlog::warn("SPA fallback 读取 index.html 失败: {}", util::path_to_utf8(index_path));
            }
            return httplib::Server::HandlerResponse::Unhandled;
        });

    // 异常兜底：人读详情仅进日志，wire 返回稳定 code
    server.set_exception_handler(
        [](const httplib::Request& req, httplib::Response& res, const std::exception_ptr& ep) {
            std::string detail = "unknown exception";
            try {
                if (ep) {
                    std::rethrow_exception(ep);
                }
            } catch (const std::exception& e) {
                detail = e.what();
            } catch (...) {
                detail = "non-std exception";
            }
            spdlog::error("HTTP handler 未捕获异常: {} {}: {}", req.method, req.path, detail);
            respond(res, error_reply(500, "internal"));
        });

#ifdef _WIN32
    const auto pid = std::to_string(_getpid());
#else
    const auto pid = std::to_string(getpid());
#endif
    server.Get("/api/status", [this, pid](const httplib::Request&, httplib::Response& res) {
        res.set_header("X-MaaWeb-Pid", pid);
        respond(res, config.get_status());
    });
    server.Get("/api/config", api_handler(config.get_config));
    server.Put("/api/config", api_handler(config.put_config));
    server.Post("/api/connect", api_handler(config.connect));
    server.Post("/api/disconnect", api_handler(config.disconnect));
    server.Get("/api/schedule/preview", [this](const httplib::Request& req, httplib::Response& res) {
        res.set_header("Cache-Control", "no-store");
        if (req.get_param_value_count("mode") > 1 || req.get_param_value_count("index") > 1) {
            respond(res, error_reply(400, "invalid_start_request"));
            return;
        }
        respond(res, config.get_schedule_preview(req.has_param("mode") ? req.get_param_value("mode") : "all", req.get_param_value("index")));
    });
    server.Post("/api/start", api_handler(config.start));
    server.Post("/api/tools/recruit/start", api_handler(config.start_recruit));
    server.Get("/api/recruit", api_handler(config.get_recruit));
    server.Post("/api/tools/operbox/start", api_handler(config.start_operbox));
    server.Get("/api/operbox", api_handler(config.get_operbox));
    server.Post("/api/tools/depot/start", api_handler(config.start_depot));
    server.Get("/api/depot", api_handler(config.get_depot));
    server.Post("/api/stop", api_handler(config.stop));
    server.Get("/api/resources/recruit-tags", api_handler(config.get_resource_recruit_tags));
    server.Get("/api/resources/operators", api_handler(config.get_resource_operators));
    server.Get("/api/resources/items", api_handler(config.get_resource_items));
    server.Get("/api/resources/stages", api_handler(config.get_resource_stages));
    server.Get("/api/resources/infrast-plans", api_handler(config.get_resource_infrast_plans));
    // 逻辑 ID 形如 builtin/<name>.json 或 imported/<32hex>.json；httplib 在匹配前已对
    // path 做百分号解码，正则路由另有 256 字节路径上限（超长按未知 /api 路由返回 JSON 404）。
    server.Get(R"(/api/resources/infrast-plans/((?:builtin|imported)/[^/]{1,255}))",
        [this](const httplib::Request& req, httplib::Response& res) {
            res.set_header("Cache-Control", "private, no-cache");
            respond(res, config.get_resource_infrast_plan(req.matches[1].str()));
        });
    server.Post("/api/resources/infrast-plans", api_handler(config.post_resource_infrast_plan));
    server.Get(R"(/api/resources/items/([A-Za-z0-9_-]{1,128})/icon)",
        [this](const httplib::Request& req, httplib::Response& res) {
            res.set_header("Cache-Control", "private, no-cache");
            respond(res, config.get_item_icon(req.matches[1].str()));
        });
    server.Get(R"(/api/resources/operators/(char_[A-Za-z0-9_]+)/avatar)",
        [this](const httplib::Request& req, httplib::Response& res) {
            res.set_header("Cache-Control", "private, no-cache");
            respond(res, config.get_operator_avatar(req.matches[1].str()));
        });
    server.Get("/api/tasks/types", api_handler(config.get_task_types));
    server.Get("/api/tasks", api_handler(config.get_tasks));
    server.Put("/api/tasks", api_handler(config.put_tasks));
    server.Put(R"(/api/tasks/([0-9]+)/params)",
        [this](const httplib::Request& req, httplib::Response& res) {
            const auto digits = req.matches[1].str();
            std::size_t index = 0;
            const auto result = std::from_chars(digits.data(), digits.data() + digits.size(), index);
            if (result.ec != std::errc { }) {
                respond(res, error_reply(400, "invalid_task_index"));
                return;
            }
            respond(res, config.put_task_params(index, req.body));
        });

    server.Get("/api/screenshot", [this](const httplib::Request&, httplib::Response& res) {
        res.set_header("Cache-Control", "no-store");
        respond(res, config.get_screenshot());
    });

    server.Post("/api/shutdown", [this, pid](const httplib::Request& req, httplib::Response& res) {
        const auto expected_pid = req.has_header("X-MaaWeb-Expected-Pid")
            ? req.get_header_value("X-MaaWeb-Expected-Pid")
            : std::string { };
        spdlog::info("POST /api/shutdown 请求 remote={} user_agent=\"{}\" expected_pid={}",
            req.remote_addr, req.get_header_value("User-Agent"),
            expected_pid.empty() ? std::string { "<absent>" } : expected_pid);
        if (!expected_pid.empty() && expected_pid != pid) {
            spdlog::warn("POST /api/shutdown 拒绝 pid_mismatch（本进程 pid={}）", pid);
            respond(res, error_reply(409, "pid_mismatch"));
            return;
        }
        schedule_shutdown();
        respond(res, json_reply(202, { { "shutting_down", true } }));
    });

    server.Post("/api/copilot", api_handler(config.start_copilot));
    server.Post("/api/copilot/upload", api_handler(config.upload_copilot));

    // 连接建立不主动发初始帧。
    server.WebSocket(
        "/ws/events", [this](const httplib::Request&, httplib::ws::WebSocket& ws) {
            handle_ws(ws);
        });

    // ---- 嵌入式静态服务（D19）----
    // 注册序必须在 /api /ws 具体路由之后：httplib 按 get_handlers_ 注册序
    // 匹配，catch-all 先注册会吞掉一切；WS 升级不经 get_handlers_（升级在
    // routing 前单独分发），不受影响。HEAD 由 httplib 并入 get_handlers_，
    // 一条 Get 注册双方法覆盖。未嵌入构建（daemon 不会选此来源）防御性跳过
    if (config.static_source == StaticSource::Embedded) {
        if (!embedded_available()) {
            spdlog::warn("嵌入资源构建缺失，仅 API 模式（不应到达：daemon 侧来源判定错位）");
        } else {
            // SPA fallback 素材检查：缺 index.html 只禁 fallback
            // 不禁其余文件服务（CMake 侧已 fail-fast，此处为防御性兜底）
            if (!embedded_open("index.html")) {
                spdlog::warn("嵌入资源缺 index.html，SPA fallback 关闭（前端构建残缺？）");
            }
            server.Get(
                "/(.*)", [this](const httplib::Request& req, httplib::Response& res) {
                    serve_embedded(req, res);
                });
        }
    }
}

// ---- 鉴权 ----

httplib::Server::HandlerResponse HttpServer::Impl::auth_filter(
    const httplib::Request& req, httplib::Response& res)
{
    // 回环来源免验
    if (is_loopback_peer(req.remote_addr)) {
        return httplib::Server::HandlerResponse::Unhandled;
    }

    // 鉴权只覆盖 REST（/api）与 WS 升级（/ws），静态 SPA 壳放开
    // ——前端产物开源无机密，数据全在 API/WS 鉴权后；远程无凭据冷开由前端
    // 门页引导输入 token，而非裸 401
    if (req.path.rfind("/api", 0) != 0 && req.path.rfind("/ws", 0) != 0) {
        return httplib::Server::HandlerResponse::Unhandled;
    }

    // Debug 构建专用免鉴权逃生口（环境变量在服务构造时快照；Release/RelWithDebInfo
    // 编译后恒 false）。仅关闭 token 校验，REST/WS 路由与静态开放策略不变。
    if (debug_auth_bypass) {
        return httplib::Server::HandlerResponse::Unhandled;
    }

    // 即使 daemon 启动检查通过，非回环且无 token 一律拒绝
    if (config.token.empty()) {
        spdlog::warn("拒绝访问 {} {}：来源 {} 非回环且服务端 token 为空",
            req.method, req.path, req.remote_addr);
        respond(res, error_reply(401, "unauthorized"));
        return httplib::Server::HandlerResponse::Handled;
    }

    // Bearer 头或 ?token= 查询参数，两者等价（浏览器导航与 WS 升级依赖后者）
    bool authorized = false;
    const std::string auth = req.get_header_value("Authorization");
    if (auth.rfind("Bearer ", 0) == 0) {
        authorized = token_equal(auth.substr(sizeof("Bearer ") - 1), config.token);
    }
    if (!authorized) {
        authorized = token_equal(req.get_param_value("token"), config.token);
    }
    if (!authorized) {
        spdlog::warn("拒绝访问 {} {}：来源 {} 鉴权失败（token 缺失或不匹配）",
            req.method, req.path, req.remote_addr);
        respond(res, error_reply(401, "unauthorized"));
        return httplib::Server::HandlerResponse::Handled;
    }
    return httplib::Server::HandlerResponse::Unhandled;
}

// ---- 嵌入式静态服务 ----

void HttpServer::Impl::serve_embedded(const httplib::Request& req, httplib::Response& res)
{
    // /api、/ws 前缀的具体路由已先行消费，漏网到此 = 未知端点。
    // 与 Directory 模式 error_handler 语义对齐：JSON 404，绝不 SPA 回退
    if (req.path.rfind("/api", 0) == 0 || req.path.rfind("/ws", 0) == 0) {
        respond(res, error_reply(404, "not_found"));
        return;
    }
    // SPA fallback 判定收敛于 provider（embedded_resolve）
    const auto file = embedded_resolve(req.path);
    if (!file) {
        res.status = httplib::StatusCode::NotFound_404;
        return;
    }
    res.status = httplib::StatusCode::OK_200;
    res.set_content(std::string(file->content), std::string(file->mime));
    // 缓存头（D19）：assets/* 文件名含内容 hash 可长效缓存；index.html 与
    // 根级文件每次回源校验——远程端旧页面必然被换下，前端升级必然生效
    res.set_header(
        "Cache-Control", file->immutable ? "public, max-age=31536000, immutable" : "no-cache");
}

// ---- WS 会话 ----

std::shared_ptr<HttpServer::Impl::WsSession> HttpServer::Impl::register_session(
    httplib::ws::WebSocket& ws)
{
    auto session = std::make_shared<WsSession>(ws);
    std::lock_guard<std::mutex> lock(sessions_mutex);
    session->id = next_session_id++;
    sessions.push_back(session);
    return session;
}

void HttpServer::Impl::unregister_session(const std::shared_ptr<WsSession>& session)
{
    std::lock_guard<std::mutex> lock(sessions_mutex);
    std::erase(sessions, session);
}

void HttpServer::Impl::drain(WsSession& session)
{
    for (;;) {
        std::string frame;
        {
            std::lock_guard<std::mutex> lock(session.mutex);
            auto next = session.queue.pop();
            if (!next) {
                return;
            }
            frame = std::move(*next);
        }
        // 发送失败 = 对端已死，read() 会随即 Fail 结束 handler
        if (!session.ws.send(frame)) {
            spdlog::debug("WS #{} 发送失败（{} 字节），对端可能已断开", session.id, frame.size());
            return;
        }
    }
}

void HttpServer::Impl::handle_ws(httplib::ws::WebSocket& ws)
{
    auto session = register_session(ws);
    // read 超时既是最长等待也是排空节奏上界
    ws.set_read_timeout(kWsDrainIntervalSec, kWsDrainIntervalUsec);
    spdlog::debug("WS #{} 连接建立", session->id);

    std::string msg;
    bool closed_for_slow_consumer = false;
    for (;;) {
        const auto result = ws.read(msg);
        bool close_requested = false;
        {
            std::lock_guard<std::mutex> lock(session->mutex);
            close_requested = session->queue.close_requested();
        }
        if (close_requested) {
            // 状态帧积压触及队列上限：直接关闭慢连接让其重连拉快照，不再排空积压帧
            ws.close();
            closed_for_slow_consumer = true;
            break;
        }
        drain(*session);
        if (result == httplib::ws::ReadResult::Fail) {
            break;
        }
        if (result == httplib::ws::ReadResult::Text) {
            // 客户端 → 服务端无消息语义，仅观测记录
            spdlog::debug("WS #{} 收到客户端消息 {} 字节", session->id, msg.size());
        }
        // Binary / Timeout：无语义，继续循环
    }

    if (!closed_for_slow_consumer) {
        drain(*session); // 收尾尽力清空在途事件（已主动关闭的慢连接 socket 不再收尾）
    }
    spdlog::debug(
        "WS #{} 连接结束（close_status={}）", session->id, static_cast<int>(ws.close_status()));
    {
        // 先注销并标记 ws_valid=false（持 close_mutex），之后 ws 析构与 stop() 锁外 close 互斥
        std::lock_guard<std::mutex> close_lock(session->close_mutex);
        unregister_session(session);
        session->ws_valid = false;
    }
}

// ---- 对外接口 ----

HttpServer::HttpServer(HttpServerConfig config)
    : impl_(std::make_unique<Impl>(std::move(config)))
{
    impl_->configure();
}

HttpServer::~HttpServer()
{
    stop();
}

bool HttpServer::start()
{
    if (impl_->running.exchange(true)) {
        return true;
    }

    // bind 同步（绑定失败结构化报错），accept 循环入专用线程
    if (!impl_->server.bind_to_port(
            impl_->config.listen.host, impl_->config.listen.port)) {
        impl_->running = false;
        spdlog::error("HTTP 监听绑定失败: {}:{}（端口被占用或地址不可用）",
            impl_->config.listen.host, impl_->config.listen.port);
        return false;
    }

    impl_->accept_thread = std::thread([this] { impl_->server.listen_after_bind(); });
    if (impl_->debug_auth_bypass) {
        spdlog::warn("调试免鉴权模式已开启（MAAWEB_DEBUG_NO_AUTH=1）："
                     "/api 与 /ws 跳过 token 校验，仅限 Debug 构建");
    }
    spdlog::info("HTTP/WS 服务就绪: http://{}:{}", impl_->config.listen.host,
        impl_->config.listen.port);
    return true;
}

void HttpServer::stop()
{
    // 先收拢延时停机 worker（即使本函数曾被调用过，析构路径也不再有后台回调线程）
    impl_->join_shutdown_worker();
    if (!impl_->running.exchange(false)) {
        return;
    }

    // 先逐个礼貌关闭 WS，再 stop() 打断 accept 与阻塞 read（v0.71 修复已含）
    std::vector<std::shared_ptr<Impl::WsSession>> active_sessions;
    {
        std::lock_guard<std::mutex> lock(impl_->sessions_mutex);
        active_sessions = impl_->sessions;
        if (!active_sessions.empty()) {
            spdlog::info("停止 HTTP/WS 服务：关闭 {} 个活跃 WS 会话", active_sessions.size());
        }
    }
    // 锁外逐个 close：慢连接的 ws.close() 阻塞不再拖住其他会话注册/注销与广播
    for (const auto& session : active_sessions) {
        std::lock_guard<std::mutex> close_lock(session->close_mutex);
        if (session->ws_valid) {
            session->ws.close();
        }
    }
    impl_->server.stop();
    if (impl_->accept_thread.joinable()) {
        impl_->accept_thread.join();
    }
    spdlog::info("HTTP/WS 服务已停止");
}

void HttpServer::broadcast_event(const std::string& type, const nlohmann::json& payload)
{
    const std::string frame = nlohmann::json { { "type", type }, { "data", payload } }.dump();
    // 背压原则：日志类（subtask/heartbeat）可丢，状态类必达
    const bool droppable = type == "subtask" || type == "heartbeat";

    struct PendingWarning {
        std::uint64_t session_id;
        std::size_t dropped_count = 0; // >0 表示丢帧采样告警的累计条数
        bool close_slow = false; // 状态帧积压触发关闭告警
    };
    std::vector<PendingWarning> warnings;

    {
        std::lock_guard<std::mutex> lock(impl_->sessions_mutex);
        for (const auto& session : impl_->sessions) {
            std::lock_guard<std::mutex> queue_lock(session->mutex);
            const bool was_closing = session->queue.close_requested();
            const WsFrameQueue::PushResult result = session->queue.push(frame, droppable);
            if (result.dropped_oldest_droppable
                && should_log_drop_count(session->queue.dropped_count())) {
                warnings.push_back({ session->id, session->queue.dropped_count(), false });
            }
            if (result.close_requested && !was_closing) {
                warnings.push_back({ session->id, 0, true });
            }
        }
    }

    // 释放会话锁后再写日志，避免日志 I/O 阻塞 drain 线程与其他会话
    for (const auto& warning : warnings) {
        if (warning.close_slow) {
            spdlog::warn("WS #{} 状态事件积压达上限，关闭慢连接", warning.session_id);
        } else {
            spdlog::warn("WS #{} 发送队列满，丢弃最旧日志事件（累计 {}）", warning.session_id,
                warning.dropped_count);
        }
    }
}

} // namespace maaweb::webui::http
