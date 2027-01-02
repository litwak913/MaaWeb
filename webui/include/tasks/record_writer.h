#pragma once

#include <functional>
#include <memory>
#include <string_view>

#include <nlohmann/json_fwd.hpp>

namespace maaweb::webui::config {
class ConfigStore;
}

namespace maaweb::webui::tasks {

class TaskRunTracker;
struct RecordTarget;

// EventBus 排空后再析构。后台线程会处理完已接收的记录再退出。
class RecordWriter {
public:
    using Commit = std::function<void(const RecordTarget&, nlohmann::json)>;

    RecordWriter(config::ConfigStore& store, const TaskRunTracker& tracker);
    RecordWriter(const TaskRunTracker& tracker, Commit commit);
    ~RecordWriter();

    // drain 线程只查询本轮映射并入槽，不读配置。
    void on_event(std::string_view type, const nlohmann::json& payload);
    // 等待调用时已入槽和正在写入的请求处理完毕，含失败的批次。
    void flush();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace maaweb::webui::tasks
