#pragma once

#include <filesystem>
#include <functional>
#include <memory>
#include <nlohmann/json_fwd.hpp>
#include <string>

namespace maaweb::webui::recognition {

enum class Kind { Depot,
    Recruit,
    OperBox };

nlohmann::json recruit_params();
nlohmann::json read_snapshot(const std::filesystem::path& data_dir,
    const std::string& client, const std::string& mode, Kind kind = Kind::Depot);

class RecognitionStore {
public:
    using Notify = std::function<void(const std::string&, const nlohmann::json&)>;
    RecognitionStore(std::filesystem::path data_dir, Notify notify);
    ~RecognitionStore();

    // 仅 EventBus drain 线程调用：按顺序转交给后台线程，退出时排空。
    void on_event(const std::string& type, const nlohmann::json& payload);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace maaweb::webui::recognition
