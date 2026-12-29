#pragma once

#include <filesystem>
#include <functional>
#include <memory>
#include <nlohmann/json_fwd.hpp>
#include <string>

namespace maaweb::webui::depot {

nlohmann::json read_snapshot(const std::filesystem::path& data_dir,
    const std::string& client, const std::string& mode);

class DepotStore {
public:
    using Notify = std::function<void(const nlohmann::json&)>;
    DepotStore(std::filesystem::path data_dir, Notify notify);
    ~DepotStore();

    // 仅 EventBus drain 线程调用：按顺序转交给后台线程，退出时排空。
    void on_event(const std::string& type, const nlohmann::json& payload);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace maaweb::webui::depot
