#pragma once

#include <filesystem>
#include <nlohmann/json_fwd.hpp>
#include <string>

namespace maaweb::webui::config {

bool write_atomic_json(const std::filesystem::path& file, const nlohmann::json& content,
    bool make_bak, std::string& error);

} // namespace maaweb::webui::config
