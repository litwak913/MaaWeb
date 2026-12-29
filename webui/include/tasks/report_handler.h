#pragma once

#include <functional>
#include <memory>
#include <nlohmann/json_fwd.hpp>
#include <string>

namespace maaweb::webui {
namespace config {
    class ConfigStore;
}
namespace net {
    class HttpQueue;
}

namespace tasks {

    class ReportHandler {
    public:
        using NotifyFailure = std::function<void(const nlohmann::json&)>;
        ReportHandler(config::ConfigStore& store, net::HttpQueue& queue, NotifyFailure notify,
            std::function<bool()> is_pc = { });
        // 先停 HttpQueue 并排空总线，再析构以完成待处理的 ID 回写。
        ~ReportHandler();

        // 在 EventBus drain 线程调用，仅检查策略和提交请求。
        void on_event(const std::string& type, const nlohmann::json& payload);

    private:
        struct Impl;
        std::unique_ptr<Impl> impl_;
    };

} // namespace tasks
} // namespace maaweb::webui
