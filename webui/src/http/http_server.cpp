#include "http/http_server.h"

#include "http/embedded_front.h"
#include "http/mime_types.h"
#include "http/token_equal.h"
#include "http/ws_frame_queue.h"
#include "main/version.h"

#include <httplib.h>
#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <deque>
#include <exception>
#include <limits>
#include <mutex>
#include <string_view>
#include <thread>
#include <vector>

namespace maaweb::webui::http {

namespace {

    // 每连接有界发送队列深度（Q19a）
    constexpr std::size_t kWsQueueLimit = 256;

    // WS read 超时 = 连接线程自排空的节奏上界（Q17a）
    constexpr time_t kWsDrainIntervalSec = 0;
    constexpr time_t kWsDrainIntervalUsec = 100 * 1000;

    // 统一 JSON 错误体（Q12a / M3）：{"error":"<code>"}，带参数时加 params 对象
    void set_json_error(httplib::Response& res, int status, std::string_view error,
        const nlohmann::json& params = nlohmann::json::object())
    {
        nlohmann::json body { { "error", error } };
        if (params.is_object() && !params.empty()) {
            body["params"] = params;
        }
        res.status = status;
        res.set_content(body.dump(), "application/json");
    }

    // 501 占位（Q2b）：001 路由表中 M2/M3 端点契约提前冻结
    void placeholder(const httplib::Request&, httplib::Response& res)
    {
        set_json_error(res, httplib::StatusCode::NotImplemented_501, "not_implemented");
    }

    // loopback 判定（Q6a）：按请求来源，不按监听地址
    bool is_loopback_peer(const std::string& remote_addr)
    {
        return remote_addr == "127.0.0.1" || remote_addr == "::1"
            || remote_addr == "::ffff:127.0.0.1";
    }

    // WS 帧序列化（Q9a）：{"type":"<type>","data":<payload>} 外层统一帧
    std::string make_ws_frame(const std::string& type, const nlohmann::json& payload)
    {
        return nlohmann::json { { "type", type }, { "data", payload } }.dump();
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

    // 读入整个文件；失败或空文件返回 false（out 清空）
    bool read_file(const std::filesystem::path& path, std::string& out)
    {
        out.clear();
        std::error_code ec;
        const auto size = std::filesystem::file_size(path, ec);
        if (ec || size == 0) {
            return false;
        }
        std::FILE* file = std::fopen(path.string().c_str(), "rb");
        if (!file) {
            return false;
        }
        out.resize(size);
        const auto read = std::fread(out.data(), 1, size, file);
        std::fclose(file);
        if (read != size) {
            out.clear();
            return false;
        }
        return true;
    }

} // namespace

struct HttpServer::Impl {
    // ---- WS 会话：连接线程即排空线程（Q17a），有界队列按可丢性背压（M3）----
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
    {
    }

    ~Impl() { join_shutdown_worker(); }

    HttpServerConfig config;

    httplib::Server server;
    std::thread accept_thread;
    std::atomic<bool> running { false };

    // 第一个命中的静态目录；空 = 全部未命中，仅 API 降级（Q3b）
    std::filesystem::path static_root;
    // SPA fallback 素材（Q4a/Q22a）：空 = fallback 关闭；每次请求重读，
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
            if (config.shutdown) {
                (void)config.shutdown();
            }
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
    // Q15a：防护默认值（httplib 默认无超时，挂起连接会永久占用线程）
    server.set_read_timeout(5);
    server.set_write_timeout(10);
    server.set_payload_max_length(8 * 1024 * 1024);

    // 静态挂载（Q3b，Directory 模式）：搜索序第一个命中者。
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
            server.set_mount_point("/", static_root.string());

            // SPA fallback 素材（Q4a）：dist 缺 index.html 属于残缺构建，只禁 fallback 不禁挂载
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

    // 鉴权（Q6a/Q16a）：pre-routing 单点，覆盖 REST 与 WS 升级
    // （v0.71：routing() 先 pre_routing 后文件匹配；WS 升级前亦先过 pre_routing；
    //   M1 前端收尾裁决：静态 SPA 壳放开，见 auth_filter）
    server.set_pre_routing_handler(
        [this](const httplib::Request& req, httplib::Response& res) {
            return auth_filter(req, res);
        });

    // 错误兜底（Q12a/Q22a）：status >= 400 时触发（含占位 501）
    server.set_error_handler(
        [this](const httplib::Request& req, httplib::Response& res) -> httplib::Server::HandlerResponse {
            // 未知 API 路由 → 统一 JSON 404（已带体的 401/501 原样放行）
            if (req.path.rfind("/api", 0) == 0) {
                if (res.body.empty()) {
                    set_json_error(res, httplib::StatusCode::NotFound_404, "not_found");
                }
                return httplib::Server::HandlerResponse::Unhandled;
            }
            // SPA fallback（Q4a/Q22a）：仅限静态族 GET 的 404；API/WS 404 已在上一分支
            // 归为 JSON。401 原样穿透——鉴权只覆盖 /api 与 /ws（见 auth_filter），
            // 401 只会出现在这两个前缀，不能被 fallback 吞掉。
            // 带扩展名的未命中资源（.js/.css 等）不 fallback，返回原 404——
            // 否则缺失 JS 会以 text/html 200 返回，触发浏览器模块 MIME 拒绝
            if (req.method == "GET" && res.status == httplib::StatusCode::NotFound_404
                && !index_path.empty() && req.path.rfind("/ws", 0) != 0
                && !has_extension(req.path)) {
                std::string html;
                if (read_file(index_path, html)) {
                    res.status = httplib::StatusCode::OK_200;
                    res.set_content(html, "text/html; charset=utf-8");
                    return httplib::Server::HandlerResponse::Handled;
                }
                spdlog::warn("SPA fallback 读取 index.html 失败: {}", index_path.string());
            }
            return httplib::Server::HandlerResponse::Unhandled;
        });

    // 异常兜底（Q12a）：人读详情仅进日志，wire 返回稳定 code
    server.set_exception_handler(
        [](const httplib::Request& req, httplib::Response& res, std::exception_ptr ep) {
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
            set_json_error(res, httplib::StatusCode::InternalServerError_500, "internal");
        });

    // ---- 路由表（Q2b）----

    // M2：钩子注入后为真实端点；未注入保持静态占位（core_mode "none"，
    // 未落地能力以 null/false 如实上报——无 core 装配的测试路径）
    server.Get("/api/status", [this](const httplib::Request&, httplib::Response& res) {
        if (config.get_status) {
            const ConfigReply reply = config.get_status();
            res.status = reply.status;
            res.set_content(reply.body, "application/json");
            return;
        }
        const nlohmann::json body = {
            { "webui_version", kWebUiVersion },
            { "core_mode", "none" },
            { "core_version", nullptr },
            { "core_loaded", false },
            { "connected", false },
            { "running", false },
            { "starting", false },
            { "current_chain", nullptr },
        };
        res.status = httplib::StatusCode::OK_200;
        res.set_content(body.dump(), "application/json");
    });

    // 连接受理（M2）：body 解析与"先选项后连接"编排归 app 组合根闭包；
    // 响应 202 + call_id，结果走 WS async_call 帧（001 REST 草案）
    server.Post("/api/connect", [this](const httplib::Request& req, httplib::Response& res) {
        if (!config.connect) {
            placeholder(req, res);
            return;
        }
        const ConfigReply reply = config.connect(req.body);
        res.status = reply.status;
        res.set_content(reply.body, "application/json");
    });

    // tasks 读写 + 类型元数据（M3）：钩子由 app 组合根装配注入，未注入保持 501
    server.Get("/api/tasks/types", [this](const httplib::Request& req, httplib::Response& res) {
        if (!config.get_task_types) {
            placeholder(req, res);
            return;
        }
        const ConfigReply reply = config.get_task_types();
        res.status = reply.status;
        res.set_content(reply.body, "application/json");
    });
    server.Get("/api/tasks", [this](const httplib::Request& req, httplib::Response& res) {
        if (!config.get_tasks) {
            placeholder(req, res);
            return;
        }
        const ConfigReply reply = config.get_tasks();
        res.status = reply.status;
        res.set_content(reply.body, "application/json");
    });
    server.Put("/api/tasks", [this](const httplib::Request& req, httplib::Response& res) {
        if (!config.put_tasks) {
            placeholder(req, res);
            return;
        }
        const ConfigReply reply = config.put_tasks(req.body);
        res.status = reply.status;
        res.set_content(reply.body, "application/json");
    });
    // 运行中单条目改参：路径下标由 http 层解析（业务校验/热更新归 app 闭包）
    server.Put(R"(/api/tasks/([0-9]+)/params)",
        [this](const httplib::Request& req, httplib::Response& res) {
            if (!config.put_task_params) {
                placeholder(req, res);
                return;
            }
            std::size_t index = 0;
            try {
                const unsigned long long value = std::stoull(req.matches[1].str());
                if (value > std::numeric_limits<std::size_t>::max()) {
                    set_json_error(res, httplib::StatusCode::BadRequest_400, "invalid_task_index");
                    return;
                }
                index = static_cast<std::size_t>(value);
            } catch (...) {
                set_json_error(res, httplib::StatusCode::BadRequest_400, "invalid_task_index");
                return;
            }
            const ConfigReply reply = config.put_task_params(index, req.body);
            res.status = reply.status;
            res.set_content(reply.body, "application/json");
        });

    // M3：start / stop 动作端点（未注入保持 501 占位）
    server.Post("/api/start", [this](const httplib::Request& req, httplib::Response& res) {
        if (!config.start) {
            placeholder(req, res);
            return;
        }
        const ConfigReply reply = config.start(req.body);
        res.status = reply.status;
        res.set_content(reply.body, "application/json");
    });
    server.Post("/api/stop", [this](const httplib::Request& req, httplib::Response& res) {
        if (!config.stop) {
            placeholder(req, res);
            return;
        }
        const ConfigReply reply = config.stop();
        res.status = reply.status;
        res.set_content(reply.body, "application/json");
    });

    // M3：截图（同步返回二进制 PNG；错误仍为统一 JSON 错误体）
    server.Get("/api/screenshot", [this](const httplib::Request& req, httplib::Response& res) {
        if (!config.get_screenshot) {
            placeholder(req, res);
            return;
        }
        const ConfigReply reply = config.get_screenshot();
        res.status = reply.status;
        res.set_header("Cache-Control", "no-store");
        res.set_content(reply.body, reply.content_type);
    });

    // P2.0：公招 Tag 词典（本地 recruitment.json 只读资源数据；缺失降级 200 available=false）
    server.Get("/api/resources/recruit-tags",
        [this](const httplib::Request& req, httplib::Response& res) {
            if (!config.get_resource_recruit_tags) {
                placeholder(req, res);
                return;
            }
            const ConfigReply reply = config.get_resource_recruit_tags();
            res.status = reply.status;
            res.set_content(reply.body, reply.content_type);
        });

    // M3.5：断开当前设备连接（同步；空闲且已连接才受理）
    server.Post("/api/disconnect", [this](const httplib::Request& req, httplib::Response& res) {
        if (!config.disconnect) {
            placeholder(req, res);
            return;
        }
        const ConfigReply reply = config.disconnect();
        res.status = reply.status;
        res.set_content(reply.body, "application/json");
    });

    // M4：优雅停机（壳/托盘退出通知 daemon；202 先返回，延时后由唯一 joinable worker 触发 config.shutdown）
    server.Post("/api/shutdown", [this](const httplib::Request& req, httplib::Response& res) {
        if (!config.shutdown) {
            placeholder(req, res);
            return;
        }
        schedule_shutdown();
        res.status = httplib::StatusCode::Accepted_202;
        res.set_content(nlohmann::json { { "shutting_down", true } }.dump(), "application/json");
    });

    // 占位端点：M3 其余能力落地前统一 501（tasks/start/stop/screenshot/disconnect 已落地，见上）
    server.Post("/api/copilot", placeholder);
    server.Post("/api/copilot/upload", placeholder);

    // config 读写（Q10a）：钩子由 app 组合根装配注入，未注入 = 保持 501 占位
    server.Get("/api/config", [this](const httplib::Request& req, httplib::Response& res) {
        if (!config.get_config) {
            placeholder(req, res);
            return;
        }
        res.status = httplib::StatusCode::OK_200;
        res.set_content(config.get_config(), "application/json");
    });
    server.Put("/api/config", [this](const httplib::Request& req, httplib::Response& res) {
        if (!config.put_config) {
            placeholder(req, res);
            return;
        }
        const ConfigReply reply = config.put_config(req.body);
        res.status = reply.status;
        res.set_content(reply.body, "application/json");
    });

    // /ws/events（Q1：只留接缝无生产者；Q11a：连接建立不主动发初始帧）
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
            // SPA fallback 素材检查（Q4a 同语义）：缺 index.html 只禁 fallback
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
    // Q6a：回环来源免验
    if (is_loopback_peer(req.remote_addr)) {
        return httplib::Server::HandlerResponse::Unhandled;
    }

    // M1 前端收尾裁决：鉴权只覆盖 REST（/api）与 WS 升级（/ws），静态 SPA 壳放开
    // ——前端产物开源无机密，数据全在 API/WS 鉴权后；远程无凭据冷开由前端
    // 门页引导输入 token，而非裸 401（001 鉴权段已同步修订）
    if (req.path.rfind("/api", 0) != 0 && req.path.rfind("/ws", 0) != 0) {
        return httplib::Server::HandlerResponse::Unhandled;
    }

    // Q13a 的守卫在 daemon 侧；此处防御性兜底：非回环且无 token 一律拒绝
    if (config.token.empty()) {
        spdlog::warn("拒绝访问 {} {}：来源 {} 非回环且服务端 token 为空",
            req.method, req.path, req.remote_addr);
        set_json_error(res, httplib::StatusCode::Unauthorized_401, "unauthorized");
        return httplib::Server::HandlerResponse::Handled;
    }

    // Q16a：Bearer 头或 ?token= 查询参数，两者等价（浏览器导航与 WS 升级依赖后者）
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
        set_json_error(res, httplib::StatusCode::Unauthorized_401, "unauthorized");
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
        set_json_error(res, httplib::StatusCode::NotFound_404, "not_found");
        return;
    }
    // SPA fallback 判定收敛于 provider（embedded_resolve，Q4a 同语义）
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
    // Q17a：read 超时既是最长等待也是排空节奏上界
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
            // M1 契约：客户端 → 服务端无消息语义（Q11a），仅观测记录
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

    // Q7a：bind 同步（绑定失败结构化报错），accept 循环入专用线程
    if (!impl_->server.bind_to_port(
            impl_->config.listen.host, impl_->config.listen.port)) {
        impl_->running = false;
        spdlog::error("HTTP 监听绑定失败: {}:{}（端口被占用或地址不可用）",
            impl_->config.listen.host, impl_->config.listen.port);
        return false;
    }

    impl_->accept_thread = std::thread([this] { impl_->server.listen_after_bind(); });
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

    // Q7a：先逐个礼貌关闭 WS，再 stop() 打断 accept 与阻塞 read（v0.71 修复已含）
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
    const std::string frame = make_ws_frame(type, payload);
    // 001 背压原则：日志类（subtask/heartbeat）可丢，状态类必达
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
