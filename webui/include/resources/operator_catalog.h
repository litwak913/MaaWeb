#pragma once

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>

#include <nlohmann/json_fwd.hpp>

namespace maaweb::webui::resources {

// 只读干员目录。头像也可独立请求，不依赖客户端先拉取列表。
class OperatorCatalog {
public:
    OperatorCatalog(std::filesystem::path resource_dir,
        std::function<std::string()> client_type_provider);
    ~OperatorCatalog();

    nlohmann::json snapshot();
    std::optional<std::string> avatar(const std::string& id);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace maaweb::webui::resources
