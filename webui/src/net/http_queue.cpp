#include "net/http_queue.h"

#include <curl/curl.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <condition_variable>
#include <ctime>
#include <deque>
#include <limits>
#include <mutex>
#include <optional>
#include <random>
#include <stdexcept>
#include <thread>
#include <utility>

namespace maaweb::webui::net {

namespace {

    using namespace std::chrono;

    bool valid_job(const HttpJob& job)
    {
        const auto& retry = job.retry;
        return retry.max_attempts_per_target > 0 && retry.backoff_base_ms >= 0 && retry.backoff_max_ms >= 0
            && std::isfinite(retry.backoff_factor) && retry.backoff_factor >= 1
            && job.connect_timeout_ms > 0 && job.total_timeout_ms > 0
            && !job.targets.empty()
            && job.targets.size() <= static_cast<std::size_t>(std::numeric_limits<int>::max() / retry.max_attempts_per_target)
            && std::ranges::all_of(job.targets, valid_http_url);
    }

    enum class Action {
        Success,
        Retry,
        Fallback,
        Fail,
        Cancel
    };

    Action classify(const HttpResponse& response, const RetryPolicy& policy)
    {
        if (!response.transport_ok) {
            switch (response.error_kind) {
            case HttpError::InvalidRequest:
            case HttpError::Initialization:
                return Action::Fail;
            case HttpError::Cancelled:
                return Action::Cancel;
            default:
                return Action::Retry;
            }
        }
        const auto status = response.status;
        if (status >= 200 && status < 300)
            return Action::Success;
        if (status >= 500 || (status == 429 && policy.retry_on_429))
            return Action::Retry;
        if (status >= 400 && status < 500 && policy.fallback_on_client_error)
            return Action::Fallback;
        return Action::Fail;
    }

    std::optional<milliseconds> retry_after(const HttpHeaders& headers, int limit_ms)
    {
        for (const auto& [name, value] : headers) {
            if (name != "retry-after" || value.empty())
                continue;
            if (value.find_first_not_of("0123456789") == std::string::npos) {
                int seconds = 0;
                const auto parsed = std::from_chars(value.data(), value.data() + value.size(), seconds);
                if (parsed.ec != std::errc { } || seconds > limit_ms / 1000)
                    return milliseconds(limit_ms);
                return milliseconds(seconds * 1000);
            }
            const auto date = curl_getdate(value.c_str(), nullptr);
            if (date != -1) {
                const double delay = std::difftime(date, std::time(nullptr)) * 1000;
                return milliseconds(static_cast<int>(std::clamp(delay, 0.0, double(limit_ms))));
            }
        }
        return std::nullopt;
    }

    milliseconds retry_delay(const HttpHeaders& headers, const RetryPolicy& policy, double base_ms)
    {
        if (auto delay = retry_after(headers, policy.backoff_max_ms))
            return *delay;
        if (policy.jitter) {
            thread_local std::mt19937 random(std::random_device { }());
            base_ms *= std::uniform_real_distribution<double>(0.8, 1.2)(random);
        }
        return milliseconds(static_cast<int>(std::min(base_ms, double(policy.backoff_max_ms))));
    }

} // namespace

struct HttpQueue::Impl {
    HttpTransport& transport;
    const std::size_t capacity;
    std::mutex mutex;
    std::condition_variable_any available;
    std::condition_variable_any backoff;
    std::condition_variable drained;
    std::deque<HttpJob> pending;
    QueueStats stats;
    bool stopping = false;
    std::once_flag stop_once;
    std::vector<std::jthread> workers; // 构造中途失败时先停止并 join 已启动的线程

    Impl(HttpTransport& transport, QueueOptions opts)
        : transport(transport)
        , capacity(opts.capacity)
    {
        if (!capacity || !opts.workers)
            throw std::invalid_argument("HttpQueue capacity and workers must be positive");
        workers.reserve(opts.workers);
        for (std::size_t i = 0; i < opts.workers; ++i)
            workers.emplace_back([this](const std::stop_token& stop) { run(stop); });
    }

    Action send_once(const HttpRequest& request, const RetryPolicy& policy, HttpJobResult& result,
        std::size_t target, int attempt, const std::stop_token& stop)
    {
        ++result.attempts;
        auto response = transport.send(request, stop);
        const auto action = classify(response, policy);
        result.status = response.status;
        result.response_headers = std::move(response.headers);
        result.error = std::move(response.error);
        spdlog::debug("HttpQueue source={} subtask={} target={} attempt={} status={} curl_code={}",
            result.source, result.subtask, target, attempt, result.status, response.curl_code);
        return action; // 在退避前释放响应体
    }

    void deliver(HttpJob& job, HttpJobResult& result, const std::stop_token& stop)
    {
        HttpRequest request;
        request.method = std::move(job.method);
        request.headers = std::move(job.headers);
        request.body = std::move(job.body);
        request.connect_timeout_ms = job.connect_timeout_ms;
        request.total_timeout_ms = job.total_timeout_ms;
        request.max_response_bytes = job.max_response_bytes;

        const auto& policy = job.retry;
        for (std::size_t i = 0; i < job.targets.size(); ++i) {
            request.url = std::move(job.targets[i]);
            double base_ms = policy.backoff_base_ms;
            for (int attempt = 0; attempt < policy.max_attempts_per_target; ++attempt) {
                if (stop.stop_requested()) {
                    result.cancelled = true;
                    result.error = "cancelled";
                    return;
                }
                const auto action = send_once(request, policy, result, i, attempt + 1, stop);
                if (action == Action::Success) {
                    result.ok = true;
                    result.target_index = static_cast<int>(i);
                    return;
                }
                if (action == Action::Cancel || action == Action::Fail) {
                    result.cancelled = action == Action::Cancel;
                    return;
                }
                if (action == Action::Fallback || attempt + 1 == policy.max_attempts_per_target)
                    break;

                const auto delay = retry_delay(result.response_headers, policy, base_ms);
                base_ms = std::min(base_ms * policy.backoff_factor, double(policy.backoff_max_ms));
                // 退避中的任务仍属在途；独立等待，避免消耗新任务的 notify_one。
                std::unique_lock lock(mutex);
                backoff.wait_for(lock, stop, delay, [] { return false; });
            }
        }
    }

    void run(const std::stop_token& stop)
    {
        for (;;) {
            HttpJob job;
            {
                std::unique_lock lock(mutex);
                available.wait(lock, stop, [&] { return stopping || !pending.empty(); });
                if (stopping || stop.stop_requested())
                    return;
                job = std::move(pending.front());
                pending.pop_front();
                ++stats.in_flight;
            }

            HttpJobResult result;
            result.source = std::move(job.source);
            result.subtask = std::move(job.subtask);
            try {
                deliver(job, result, stop);
            } catch (...) {
                // 最后一次发送没有返回响应，不能把前一次的头和状态交给业务回调。
                result.status = 0;
                result.response_headers.clear();
                result.error = "HTTP delivery exception";
            }
            if (!result.ok && result.error.empty())
                result.error = result.status ? "HTTP " + std::to_string(result.status) : "HTTP delivery failed";
            {
                std::lock_guard lock(mutex);
                --stats.in_flight;
                if (result.ok)
                    ++stats.succeeded;
                else
                    ++stats.failed;
            }
            drained.notify_one();
            if (!result.ok && !result.cancelled) {
                spdlog::warn("HttpQueue 投递失败 source={} subtask={} attempts={} status={}",
                    result.source, result.subtask, result.attempts, result.status);
            }
            if (job.on_result) {
                try {
                    job.on_result(result);
                } catch (...) {
                    spdlog::error("HttpQueue 结果回调异常 source={} subtask={}", result.source, result.subtask);
                }
            }
        }
    }
};

HttpQueue::HttpQueue(HttpTransport& transport, QueueOptions opts)
    : impl_(std::make_unique<Impl>(transport, opts))
{
}

HttpQueue::~HttpQueue()
{
    stop();
}

bool HttpQueue::enqueue(HttpJob job)
{
    if (!valid_job(job)) {
        spdlog::warn("HttpQueue 拒绝非法任务");
        return false;
    }
    auto& q = *impl_;
    std::optional<HttpJob> dropped; // 锁外销毁回调捕获的对象
    {
        std::unique_lock lock(q.mutex);
        if (q.stopping) {
            lock.unlock();
            spdlog::debug("HttpQueue 已停机，拒绝入队");
            return false;
        }
        q.pending.push_back(std::move(job));
        if (q.pending.size() > q.capacity) {
            dropped.emplace(std::move(q.pending.front()));
            q.pending.pop_front();
            ++q.stats.dropped;
        }
    }
    q.available.notify_one();
    if (dropped)
        spdlog::warn("HttpQueue 已满，丢弃最旧任务 source={} subtask={}", dropped->source, dropped->subtask);
    return true;
}

void HttpQueue::stop(std::chrono::milliseconds drain_budget)
{
    auto& q = *impl_;
    std::call_once(q.stop_once, [&] {
        std::deque<HttpJob> dropped;
        std::unique_lock lock(q.mutex);
        q.stopping = true;
        dropped.swap(q.pending);
        q.stats.dropped += dropped.size();
        q.available.notify_all();
        const bool finished = q.drained.wait_for(lock, drain_budget, [&] { return q.stats.in_flight == 0; });
        lock.unlock();
        if (!finished) {
            for (auto& worker : q.workers)
                worker.request_stop();
        }
        for (auto& worker : q.workers)
            worker.join();
        if (!dropped.empty() || !finished)
            spdlog::info("HttpQueue 停机：丢弃待发任务 {}，排空超时={}", dropped.size(), !finished);
    });
}

QueueStats HttpQueue::stats() const
{
    std::lock_guard lock(impl_->mutex);
    auto snapshot = impl_->stats;
    snapshot.queued = impl_->pending.size();
    return snapshot;
}

} // namespace maaweb::webui::net
