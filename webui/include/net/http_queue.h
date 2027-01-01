#pragma once

#include "net/http_client.h"

#include <chrono>
#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace maaweb::webui::net {

struct RetryPolicy {
    int max_attempts_per_target = 3; // 含首次
    int backoff_base_ms = 3000;
    double backoff_factor = 1.5;
    int backoff_max_ms = 30000;
    bool jitter = true; // ±20%；Retry-After 不抖动
    bool retry_on_429 = true;
    bool fallback_on_client_error = false;
};

struct HttpJobResult {
    std::string source;
    std::string subtask;
    bool ok = false;
    bool cancelled = false;
    long status = 0;
    HttpHeaders response_headers; // 仅最后一次响应，键名小写，保留重复项
    int attempts = 0; // 跨目标累计
    int target_index = -1; // 成功目标下标
    std::string error; // 脱敏摘要
};

struct HttpJob {
    std::string source; // source/subtask 仅放可记录的分类名
    std::string subtask;
    std::string method = "POST";
    std::vector<std::string> targets;
    HttpHeaders headers;
    std::string body;
    RetryPolicy retry;
    int connect_timeout_ms = 5000;
    int total_timeout_ms = 15000;
    std::size_t max_response_bytes = std::size_t { 16 } * 1024;
    // 已开始的任务在 worker 上回调一次（含取消）。须非阻塞，不得在回调中 stop 或销毁队列。
    std::function<void(const HttpJobResult&)> on_result;
};

struct QueueOptions {
    std::size_t capacity = 64; // 只计待发任务
    std::size_t workers = 1;
};

struct QueueStats {
    std::size_t queued = 0;
    std::size_t in_flight = 0;
    std::size_t succeeded = 0;
    std::size_t failed = 0; // 含在途取消
    std::size_t dropped = 0; // 仅计已接受但未开始的任务
};

class HttpQueue {
public:
    // transport 必须比队列活得久；多个 worker 可能并发调用 send。
    explicit HttpQueue(HttpTransport& transport, QueueOptions opts = { });
    ~HttpQueue();
    HttpQueue(const HttpQueue&) = delete;
    HttpQueue& operator=(const HttpQueue&) = delete;

    // 不等待网络或空位。满时淘汰最旧待发项并返回 true，false 表示本次提交被拒绝。
    bool enqueue(HttpJob job);
    // 拒收并丢弃待发项，预算耗尽后请求取消在途任务；等全部 worker 退出才返回。
    void stop(std::chrono::milliseconds drain_budget = std::chrono::milliseconds(2000));
    QueueStats stats() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace maaweb::webui::net
