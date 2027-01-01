#include "tasks/report_handler.h"

#include "bus/event_normalizer.h"
#include "config/config_store.h"
#include "net/http_queue.h"

#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <condition_variable>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

namespace maaweb::webui::tasks {

namespace {

    using Json = nlohmann::json;
    constexpr std::string_view kPenguin = "ReportToPenguinStats";
    constexpr std::string_view kYituliu = "ReportToYituliu";

    bool ascii_equal(std::string_view value, std::string_view lower)
    {
        return std::ranges::equal(value, lower, [](char c, char expected) {
            return (c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c) == expected;
        });
    }

    bool penguin_authorization(std::string_view value)
    {
        const auto begin = value.find_first_not_of(" \t");
        if (begin == std::string_view::npos)
            return false;
        value.remove_prefix(begin);
        return ascii_equal(value.substr(0, value.find_first_of(" \t")), "penguinid");
    }

    net::HttpHeaders report_headers(const Json& payload, bool penguin)
    {
        net::HttpHeaders result;
        bool content_type = false;
        if (const auto headers = payload.find("headers"); headers != payload.end() && headers->is_object()) {
            for (const auto& [name, field] : headers->items()) {
                if (!field.is_string())
                    continue;
                const auto& value = field.get_ref<const std::string&>();
                // Core 的两种上报可能共用 extra_headers，企鹅授权不能转交给一图流。
                if (!penguin && ascii_equal(name, "authorization") && penguin_authorization(value))
                    continue;
                if (ascii_equal(name, "content-type"))
                    content_type = true;
                result.emplace_back(name, value);
            }
        }
        if (!content_type)
            result.emplace_back("Content-Type", "application/json; charset=utf-8");
        return result;
    }

} // namespace

struct ReportHandler::Impl {
    config::ConfigStore& store;
    net::HttpQueue& queue;
    NotifyFailure notify;
    std::function<bool()> is_pc;

    // 单个待写槽：保留最先收到的 ID，写盘期间不占用槽锁。
    std::mutex mutex;
    std::condition_variable_any ready;
    std::string pending_id;
    std::jthread writer;

    Impl(config::ConfigStore& config, net::HttpQueue& http, NotifyFailure failure, std::function<bool()> pc)
        : store(config)
        , queue(http)
        , notify(std::move(failure))
        , is_pc(std::move(pc))
        , writer([this](const std::stop_token& stop) { write_ids(stop); })
    {
    }

    void write_ids(const std::stop_token& stop)
    {
        for (;;) {
            std::string id;
            {
                std::unique_lock lock(mutex);
                if (!ready.wait(lock, stop, [this] { return !pending_id.empty(); }))
                    return;
                id.swap(pending_id);
            }
            try {
                store.update_third_party_id_if_empty("penguin_id", std::move(id));
            } catch (...) {
                spdlog::error("企鹅 ID 回写异常");
            }
        }
    }

    void on_penguin_result(const net::HttpJobResult& result, const std::string& host)
    {
        if (result.cancelled)
            return;
        if (!result.ok) {
            // HttpQueue 已统一记录失败 warning；WS 仅暴露状态和固定的错误分类。
            Json event = { { "ts", bus::system_now_ms() }, { "subtask", kPenguin },
                { "host", host }, { "attempts", result.attempts } };
            if (result.status)
                event["status"] = result.status;
            else
                event["error"] = "transport_error";
            if (notify)
                notify(event);
            return;
        }
        for (const auto& [name, value] : result.response_headers) {
            if (name != "x-penguin-set-penguinid" || value.empty())
                continue;
            // 网络返回的头是原始字节，ID 只接受可见 ASCII。
            if (!std::ranges::all_of(value, [](unsigned char c) { return c >= 0x21 && c <= 0x7e; }))
                continue;
            {
                std::lock_guard lock(mutex);
                if (pending_id.empty())
                    pending_id = value;
            }
            ready.notify_one();
            return;
        }
    }
};

ReportHandler::ReportHandler(config::ConfigStore& store, net::HttpQueue& queue, NotifyFailure notify,
    std::function<bool()> is_pc)
    : impl_(std::make_unique<Impl>(store, queue, std::move(notify), std::move(is_pc)))
{
}

ReportHandler::~ReportHandler() = default;

void ReportHandler::on_event(const std::string& type, const Json& payload)
{
    if (type != "report.request" || !payload.is_object())
        return;
    const auto subtask = payload.find("subtask");
    const bool penguin = subtask != payload.end() && *subtask == std::string(kPenguin);
    if (!penguin && (subtask == payload.end() || *subtask != std::string(kYituliu))) {
        spdlog::debug("忽略未知上报类型");
        return;
    }
    const auto url = payload.find("url");
    const auto body = payload.find("body");
    const auto parts = url != payload.end() && url->is_string()
        ? net::http_url_parts(url->get_ref<const std::string&>())
        : std::nullopt;
    if (!parts || body == payload.end() || !body->is_string() || body->get_ref<const std::string&>().empty()) {
        spdlog::warn("忽略 URL 或正文无效的上报");
        return;
    }
    if ((penguin && impl_->store.is_txwy()) || (impl_->is_pc && impl_->is_pc())) {
        spdlog::info("当前客户端跳过上报: {}", penguin ? kPenguin : kYituliu);
        return;
    }

    net::HttpJob job;
    job.source = "report";
    job.subtask = penguin ? kPenguin : kYituliu;
    job.body = body->get_ref<const std::string&>();
    job.headers = report_headers(payload, penguin);
    const auto& original = url->get_ref<const std::string&>();
    job.targets.push_back(original);
    if (penguin) {
        if (parts->scheme == "https" && ascii_equal(parts->host, "penguin-stats.io")) {
            // 只替换已解析且精确匹配的主机，原始端口、路径及查询（含转义）保持不变。
            const auto end = original.find_first_of(":/?#", original.find("://") + 3);
            std::string backup = "https://penguin-stats.cn";
            if (end != std::string::npos)
                backup.append(original, end);
            job.targets.push_back(std::move(backup));
        }
        job.retry.fallback_on_client_error = true;
        job.on_result = [impl = impl_.get(), host = parts->host](const net::HttpJobResult& result) {
            impl->on_penguin_result(result, host);
        };
    }
    impl_->queue.enqueue(std::move(job));
}

} // namespace maaweb::webui::tasks
