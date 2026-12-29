#include "resources/item_catalog.h"
#include "resources/file_fingerprint.h"
#include "resources/local_png.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <map>
#include <mutex>
#include <string_view>
#include <utility>

namespace maaweb::webui::resources {
namespace {
    using Json = nlohmann::json;
    namespace fs = std::filesystem;

    struct Translation {
        const char* client;
        const char* locale;
    };
    constexpr Translation translations[] = {
        { "Official", "zh-cn" }, { "YoStarEN", "en-us" }, { "YoStarJP", "ja-jp" },
        { "YoStarKR", "ko-kr" }, { "txwy", "zh-tw" }
    };

    bool drop_candidate(std::string_view id)
    {
        // MaaWpfGui FightTaskUserControlModel.InitDrops / _excludedValues
        constexpr std::string_view excluded[] = {
            "3213", "3223", "3233", "3243", "3253", "3263", "3273", "3283",
            "7001", "7002", "7003", "7004", "4004", "4005", "3105", "3131",
            "3132", "3133", "6001", "3141", "4002", "32001", "30115", "30125",
            "30135", "30145", "30155", "30165"
        };
        unsigned int value;
        const auto end = id.data() + id.size();
        const auto parsed = std::from_chars(id.data(), end, value);
        return parsed.ec == std::errc() && parsed.ptr == end && value <= 2147483647
            && std::ranges::find(excluded, id) == std::end(excluded);
    }

    bool valid_id(const std::string& id)
    {
        return !id.empty() && id.size() <= 128
            && id.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-")
            == std::string::npos;
    }

    Json make_item(const std::string& id, const Json& item)
    {
        Json formula = Json::object();
        if (auto it = item.find("formula"); it != item.end() && it->is_object()) {
            for (const auto& [key, count] : it->items()) {
                if (valid_id(key) && count.is_number_integer() && count > 0 && count <= 2147483647) {
                    formula[key] = count;
                }
            }
        }
        const auto field = [&](const char* key, Json fallback) {
            auto it = item.find(key);
            return it != item.end() && it->is_number_integer() && *it >= -2147483647
                    && *it <= 2147483647
                ? *it
                : fallback;
        };
        const auto kind = item.find("classifyType");
        return { { "id", id }, { "name", item.at("name") }, { "labels", Json::object() },
            { "classify_type", kind != item.end() && kind->is_string() ? *kind : Json("NONE") },
            { "rarity", field("rarity", nullptr) }, { "sort_id", field("sortId", 2147483647) },
            { "formula", std::move(formula) }, { "drop_candidate", drop_candidate(id) } };
    }
} // namespace

struct ItemCatalog::Impl {
    fs::path root;
    std::function<std::string()> client_type;
    std::mutex mutex;
    std::array<FileFingerprint, std::size(translations)> files { };
    std::optional<fs::file_time_type> icons_mtime;
    std::map<std::string, Json> items;
    std::string source = "none";

    fs::path icons() const { return root / "template" / "items"; }

    void refresh()
    {
        if (root.empty())
            return;
        std::array<fs::path, std::size(translations)> paths;
        auto next = files;
        for (std::size_t i = 0; i < paths.size(); ++i) {
            paths[i] = (i == 0 ? root : root / "global" / translations[i].client / "resource")
                / "item_index.json";
            next[i] = fingerprint_of(paths[i]);
        }
        if (files == next)
            return;
        files = next;
        icons_mtime.reset();
        items.clear();
        source = "none";
        for (std::size_t i = 0; i < paths.size(); ++i) {
            if (!files[i].exists)
                continue;
            std::ifstream in(paths[i], std::ios::binary);
            const auto doc = Json::parse(in, nullptr, false);
            if (!doc.is_object())
                continue;
            for (const auto& [id, item] : doc.items()) {
                const auto name = item.find("name");
                if (!valid_id(id) || name == item.end() || !name->is_string()
                    || name->get_ref<const std::string&>().find_first_not_of(" \t\r\n") == std::string::npos) {
                    continue;
                }
                if (source == "none")
                    source = i == 0 ? "base" : "global";
                auto [it, added] = items.try_emplace(id);
                if (added)
                    it->second = make_item(id, item);
                it->second["labels"][translations[i].locale] = *name;
            }
        }
    }

    void refresh_icons()
    {
        if (items.empty())
            return;
        std::error_code ec;
        const auto mtime = fs::last_write_time(icons(), ec);
        if (!ec && icons_mtime == mtime)
            return;
        for (auto& [id, row] : items) {
            row["has_icon"] = !ec && is_png_file(icons() / (id + ".png"));
        }
        icons_mtime = mtime;
    }
};

ItemCatalog::ItemCatalog(fs::path resource_dir, std::function<std::string()> client_type)
    : impl_(std::make_unique<Impl>())
{
    impl_->root = std::move(resource_dir);
    impl_->client_type = std::move(client_type);
}

ItemCatalog::~ItemCatalog() = default;

Json ItemCatalog::snapshot()
{
    const auto client = impl_->client_type();
    const char* locale = "zh-cn";
    for (const auto& tr : translations) {
        if (client == tr.client)
            locale = tr.locale;
    }
    std::lock_guard lock(impl_->mutex);
    impl_->refresh();
    impl_->refresh_icons();
    Json rows = Json::array();
    for (const auto& [id, item] : impl_->items) {
        auto& row = rows.emplace_back(item);
        auto& labels = row["labels"];
        row["available_in_client"] = labels.contains(locale);
        for (const auto& tr : translations) {
            if (!labels.contains(tr.locale))
                labels[tr.locale] = row["name"];
        }
        row["client_name"] = labels.at(locale);
    }
    std::stable_sort(rows.begin(), rows.end(), [](const Json& a, const Json& b) {
        return a.at("sort_id") < b.at("sort_id");
    });
    return { { "available", !rows.empty() }, { "source", impl_->source },
        { "client_type", client }, { "items", std::move(rows) } };
}

std::optional<std::string> ItemCatalog::icon(const std::string& id)
{
    {
        std::lock_guard lock(impl_->mutex);
        impl_->refresh();
        if (!impl_->items.contains(id))
            return std::nullopt;
    }
    return read_local_png(impl_->icons() / (id + ".png"));
}

} // namespace maaweb::webui::resources
