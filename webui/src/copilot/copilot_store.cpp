#include "copilot/copilot_store.h"

#include "util/file_io.h"

#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <cctype>
#include <random>
#include <system_error>
#include <utility>

namespace maaweb::webui::copilot {

namespace fs = std::filesystem;

namespace {
    using Json = nlohmann::json;

    bool valid_original_name(std::string_view name)
    {
        if (name.size() <= 5 || name.size() > 255 || name.starts_with('.')
            || name.find_first_of("/\\:*?\"<>|") != name.npos
            || std::ranges::any_of(name, [](unsigned char c) { return c < 32 || c == 127; })) {
            return false;
        }
        return std::ranges::equal(name.substr(name.size() - 5), std::string_view(".json"),
            [](unsigned char a, char b) { return std::tolower(a) == b; });
    }

    std::string new_filename()
    {
        std::random_device random;
        std::uniform_int_distribution<unsigned> digit(0, 15);
        std::string name(32, '0');
        for (char& ch : name) {
            ch = "0123456789abcdef"[digit(random)];
        }
        return name + ".json";
    }

    bool nonblank(const Json& obj, const char* key)
    {
        const auto it = obj.find(key);
        return it != obj.end() && it->is_string()
            && it->get_ref<const std::string&>().find_first_not_of(" \t\r\n") != std::string::npos;
    }

    bool coordinates(const Json& value, bool integer)
    {
        return value.is_array() && value.size() == 2 && std::ranges::all_of(value, [integer](const Json& v) {
            return integer ? v.is_number_integer() : v.is_number();
        });
    }

    bool role_counts(const Json& obj)
    {
        return obj.is_object() && std::ranges::all_of(obj, [](const Json& v) { return v.is_number_integer(); });
    }

    // 返回第一个不符合 core 读取要求的字段（JSON Pointer）。干员要求与地图支持交给 core。
    std::string check_opers(const Json& opers)
    {
        if (!opers.is_array())
            return "/opers";
        for (std::size_t i = 0; i < opers.size(); ++i) {
            if (!nonblank(opers[i], "name"))
                return "/opers/" + std::to_string(i) + "/name";
        }
        return { };
    }

    bool rectangle(const Json& obj, const char* key)
    {
        if (!obj.contains(key))
            return false;
        const auto& rect = obj.at(key);
        return rect.is_array() && rect.size() == 4
            && std::ranges::all_of(rect, [](const Json& v) { return v.is_number_integer(); })
            && rect[2] > 0 && rect[3] > 0;
    }

    std::string check_actions(const Json& obj)
    {
        if (!obj.contains("actions") || !obj.at("actions").is_array())
            return "/actions";
        const auto& actions = obj.at("actions");
        for (std::size_t i = 0; i < actions.size(); ++i) {
            const auto& a = actions[i];
            const auto path = "/actions/" + std::to_string(i);
            if (!a.is_object())
                return path;
            if (a.contains("type") && !nonblank(a, "type"))
                return path + "/type";
            auto type = a.value("type", "Deploy");
            std::ranges::transform(type, type.begin(), [](unsigned char c) { return std::tolower(c); });
            if (a.contains("location") && !coordinates(a.at("location"), true))
                return path + "/location";
            if (type == "movecamera" || type == "移动镜头") {
                if (!a.contains("distance") || !coordinates(a.at("distance"), false))
                    return path + "/distance";
            } else if (type == "setunitlocation" || type == "设置单位坐标") {
                if (!nonblank(a, "name"))
                    return path + "/name";
                if (!a.contains("location"))
                    return path + "/location";
            } else if (type == "click" || type == "点击") {
                if (a.contains("rect") ? !rectangle(a, "rect") : !a.contains("location"))
                    return path + "/rect";
            } else if (type == "swipe" || type == "滑动") {
                if (!rectangle(a, "begin"))
                    return path + "/begin";
                if (!rectangle(a, "end"))
                    return path + "/end";
            }
            if (a.contains("tool_men") && !role_counts(a.at("tool_men")))
                return path + "/tool_men";
        }
        return { };
    }

    std::string check_sss(const Json& doc)
    {
        if (!doc.contains("tool_men") || !role_counts(doc.at("tool_men")))
            return "/tool_men";
        if (doc.contains("equipment")) {
            const auto& equipment = doc.at("equipment");
            if (!equipment.is_array() || !std::ranges::all_of(equipment, [](const Json& v) {
                    return v == "A" || v == "a" || v == "B" || v == "b";
                }))
                return "/equipment";
        }
        for (const auto* key : { "drops", "blacklist" }) {
            if (!doc.contains(key))
                continue;
            const auto& values = doc.at(key);
            if (!values.is_array() || !std::ranges::all_of(values, [](const Json& v) { return v.is_string(); }))
                return std::string("/") + key;
        }
        if (!doc.contains("stages") || !doc.at("stages").is_array() || doc.at("stages").empty())
            return "/stages";
        const auto& stages = doc.at("stages");
        for (std::size_t i = 0; i < stages.size(); ++i) {
            const auto& stage = stages[i];
            auto path = "/stages/" + std::to_string(i);
            if (!nonblank(stage, "stage_name"))
                return path + "/stage_name";
            if (!stage.contains("draw_as_possible") || !stage.at("draw_as_possible").is_boolean())
                return path + "/draw_as_possible";
            if (auto error = check_actions(stage); !error.empty())
                return path + error;
            if (!stage.contains("strategies") || !stage.at("strategies").is_array())
                return path + "/strategies";
            const auto& strategies = stage.at("strategies");
            for (std::size_t j = 0; j < strategies.size(); ++j) {
                const auto& strategy = strategies[j];
                const auto prefix = path + "/strategies/" + std::to_string(j);
                if (!strategy.contains("tool_men") || !role_counts(strategy.at("tool_men")))
                    return prefix + "/tool_men";
                if (!strategy.contains("location") || !coordinates(strategy.at("location"), true))
                    return prefix + "/location";
            }
        }
        return { };
    }

    std::string check_fields(const Json& doc, bool sss)
    {
        if (!nonblank(doc, "stage_name"))
            return "/stage_name";
        if (doc.contains("opers")) {
            if (auto error = check_opers(doc.at("opers")); !error.empty())
                return error;
        }
        if (doc.contains("groups")) {
            const auto& groups = doc.at("groups");
            if (!groups.is_array())
                return "/groups";
            for (std::size_t i = 0; i < groups.size(); ++i) {
                const auto path = "/groups/" + std::to_string(i);
                const auto& group = groups[i];
                if (!nonblank(group, "name"))
                    return path + "/name";
                if (!group.contains("opers"))
                    return path + "/opers";
                if (auto error = check_opers(group.at("opers")); !error.empty())
                    return path + error;
            }
        }
        return sss ? check_sss(doc) : check_actions(doc);
    }

    Result parse(std::string_view bytes, std::string* normalized = nullptr)
    {
        if (bytes.size() > kMaxBytes)
            return { { }, "copilot_too_large" };
        // 限制嵌套深度，避免后续序列化和 core 解析递归过深。
        bool too_deep = false;
        const auto limit_depth = [&](int depth, Json::parse_event_t, Json&) {
            if (depth > 64)
                too_deep = true;
            return !too_deep;
        };
        if (bytes.find('\0') != bytes.npos)
            return { { }, "invalid_copilot_content", "", "invalid_json" };
        auto doc = Json::parse(bytes, limit_depth, false);
        if (too_deep)
            return { { }, "invalid_copilot_content", "", "too_deep" };
        if (!doc.is_object())
            return { { }, "invalid_copilot_content", "", doc.is_discarded() ? "invalid_json" : "expected_object" };
        const bool sss = doc.contains("type") && doc.at("type") == "SSS";
        // SSS 协议允许省略分层 actions，core 却会直接 at("actions")。
        if (normalized && sss && doc.contains("stages") && doc.at("stages").is_array()) {
            for (auto& stage : doc.at("stages")) {
                if (stage.is_object() && !stage.contains("actions"))
                    stage["actions"] = Json::array();
            }
        }
        if (auto field = check_fields(doc, sss); !field.empty()) {
            return { { }, "invalid_copilot_content", field, "invalid_field" };
        }
        if (normalized) {
            // 统一序列化，确保 core 和校验器看到相同的键值。
            *normalized = doc.dump();
            if (normalized->size() > kMaxBytes)
                return { { }, "copilot_too_large" };
        }
        Job job;
        job.stage_name = doc.at("stage_name").get<std::string>();
        job.task_type = job.stage_name.starts_with("mem_") ? "ParadoxCopilot" : "Copilot";
        if (sss)
            job.task_type = "SSSCopilot";
        return { std::move(job) };
    }
} // namespace

Result upload(const fs::path& data_dir, std::string_view filename, std::string_view content)
{
    if (!valid_original_name(filename))
        return { { }, "invalid_copilot_filename" };
    std::string bytes;
    auto result = parse(content, &bytes);
    if (!result.ok())
        return result;
    const auto dir = data_dir / "copilot";
    std::error_code ec;
    fs::create_directories(dir, ec);
    if (ec || !fs::is_directory(fs::symlink_status(dir, ec)))
        return { { }, "copilot_write_failed" };
    result.job.path = dir / new_filename();
    if (fs::symlink_status(result.job.path, ec).type() != fs::file_type::not_found)
        return { { }, "copilot_write_failed" };
    std::string error;
    if (!util::write_atomic_bytes(result.job.path, bytes, error)) {
        spdlog::warn("Copilot 作业保存失败: {}", error);
        return { { }, "copilot_write_failed" };
    }
    return result;
}

Result load(const fs::path& data_dir, std::string_view filename)
{
    if (filename.size() != 37 || !filename.ends_with(".json")
        || filename.substr(0, 32).find_first_not_of("0123456789abcdef") != filename.npos)
        return { { }, "invalid_copilot_filename" };
    const auto dir = data_dir / "copilot";
    const auto path = dir / std::string(filename);
    std::error_code ec;
    const auto directory = fs::symlink_status(dir, ec);
    if (directory.type() == fs::file_type::not_found)
        return { { }, "copilot_not_found" };
    if (!fs::is_directory(directory))
        return { { }, "copilot_read_failed" };
    const auto file = fs::symlink_status(path, ec);
    if (file.type() == fs::file_type::not_found)
        return { { }, "copilot_not_found" };
    if (!fs::is_regular_file(file))
        return { { }, "copilot_read_failed" };
    const auto size = fs::file_size(path, ec);
    if (ec)
        return { { }, "copilot_read_failed" };
    if (size > kMaxBytes)
        return { { }, "copilot_too_large" };
    auto content = util::read_file_bytes(path, kMaxBytes);
    if (!content)
        return { { }, "copilot_read_failed" };
    auto result = parse(*content);
    result.job.path = path;
    return result;
}

} // namespace maaweb::webui::copilot
