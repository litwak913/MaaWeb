#pragma once

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>

#include <nlohmann/json_fwd.hpp>

namespace maaweb::webui::resources {

class ItemCatalog {
public:
    ItemCatalog(std::filesystem::path resource_dir, std::function<std::string()> client_type);
    ~ItemCatalog();
    nlohmann::json snapshot();
    std::optional<std::string> icon(const std::string& id);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace maaweb::webui::resources
