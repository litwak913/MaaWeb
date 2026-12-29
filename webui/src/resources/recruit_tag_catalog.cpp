#include "resources/recruit_tag_catalog.h"

#include <spdlog/spdlog.h>

#include <cstdint>
#include <fstream>
#include <mutex>
#include <unordered_map>
#include <utility>
#include <vector>

namespace maaweb::webui::resources {

namespace {

    struct TagTable {
        bool has_tags_object = false;
        std::vector<std::pair<std::string, std::string>> entries;
        std::unordered_map<std::string, std::string> by_id;
    };

    struct LabelSource {
        std::string_view locale;
        std::filesystem::path relative_path;
    };

    // 对齐 MaaWpfGui ClientDirectoryMapper + ClientType.ToCustomString()：
    // zh-tw -> txwy，en-us -> YoStarEN，ja-jp -> YoStarJP，ko-kr -> YoStarKR。
    const std::array<LabelSource, 5> kLabelSources = { {
        { "zh-cn", "recruitment.json" },
        { "zh-tw", "global/txwy/resource/recruitment.json" },
        { "en-us", "global/YoStarEN/resource/recruitment.json" },
        { "ja-jp", "global/YoStarJP/resource/recruitment.json" },
        { "ko-kr", "global/YoStarKR/resource/recruitment.json" },
    } };

    // 只解析 recruitment.json 的 tags 对象（与 WPF DataHelper.ParseRecruit 一致，
    // 不要求 operators 字段存在），仅保留非空 key 与非空字符串 value。
    TagTable parse_tags_file(const std::filesystem::path& path)
    {
        TagTable table;
        try {
            std::ifstream stream(path, std::ios::binary);
            if (!stream) {
                return table;
            }
            nlohmann::json doc = nlohmann::json::parse(
                stream, nullptr, /*allow_exceptions=*/false);
            if (doc.is_discarded() || !doc.is_object()) {
                return table;
            }
            const auto it = doc.find("tags");
            if (it == doc.end() || !it->is_object()) {
                return table;
            }
            table.has_tags_object = true;
            for (const auto& item : it->items()) {
                const std::string& key = item.key();
                const auto& value = item.value();
                if (key.empty() || !value.is_string()) {
                    continue;
                }
                std::string name = value.get<std::string>();
                if (name.empty()) {
                    continue;
                }
                table.by_id.emplace(key, name);
                table.entries.emplace_back(key, std::move(name));
            }
        } catch (const std::exception& e) {
            spdlog::warn("读取公招 Tag 文件异常（忽略该文件）: {}（{}）",
                path.string(), e.what());
        }
        return table;
    }

    nlohmann::json unavailable_snapshot(std::string_view client_type)
    {
        return nlohmann::json {
            { "available", false },
            { "source", "none" },
            { "client_type", std::string(client_type) },
            { "tags", nlohmann::json::array() },
            { "prefer_tag_ids", nlohmann::json::array() },
        };
    }

    struct FileFingerprint {
        bool exists = false;
        std::uintmax_t size = 0;
        std::int64_t mtime_ticks = 0;

        bool operator==(const FileFingerprint&) const = default;
    };

    FileFingerprint fingerprint_of(const std::filesystem::path& path)
    {
        std::error_code ec;
        if (!std::filesystem::is_regular_file(path, ec) || ec) {
            return { };
        }
        const std::uintmax_t size = std::filesystem::file_size(path, ec);
        if (ec) {
            return { };
        }
        std::error_code mtime_ec;
        const auto mtime = std::filesystem::last_write_time(path, mtime_ec);
        if (mtime_ec) {
            return { };
        }
        return { true, size,
            static_cast<std::int64_t>(mtime.time_since_epoch().count()) };
    }

} // namespace

std::filesystem::path recruit_client_tags_relative_path(std::string_view client_type)
{
    if (client_type == "Official" || client_type == "Bilibili") {
        return std::filesystem::path("recruitment.json");
    }
    return std::filesystem::path("global")
        / std::filesystem::path(client_type) / "resource" / "recruitment.json";
}

nlohmann::json build_recruit_tags_snapshot(
    const std::filesystem::path& resource_dir, std::string_view client_type)
{
    try {
        if (resource_dir.empty()
            || !std::filesystem::is_directory(resource_dir)) {
            return unavailable_snapshot(client_type);
        }

        const bool is_base = client_type == "Official" || client_type == "Bilibili";
        const TagTable client_tags
            = parse_tags_file(resource_dir / recruit_client_tags_relative_path(client_type));
        if (!client_tags.has_tags_object || client_tags.entries.empty()) {
            spdlog::warn("公招 Tag 词典不可用（客户端 recruitment.json 缺失或无有效 tags）: "
                         "client_type={} dir={}",
                client_type, resource_dir.string());
            return unavailable_snapshot(client_type);
        }

        std::array<TagTable, kLabelSources.size()> label_tables;
        for (std::size_t i = 0; i < kLabelSources.size(); ++i) {
            label_tables[i]
                = parse_tags_file(resource_dir / kLabelSources[i].relative_path);
        }

        nlohmann::json tags = nlohmann::json::array();
        for (const auto& [id, client_name] : client_tags.entries) {
            nlohmann::json labels = nlohmann::json::object();
            for (std::size_t i = 0; i < kLabelSources.size(); ++i) {
                std::string display_name = client_name;
                if (label_tables[i].has_tags_object) {
                    if (const auto found = label_tables[i].by_id.find(id);
                        found != label_tables[i].by_id.end()) {
                        display_name = found->second;
                    }
                }
                labels[std::string(kLabelSources[i].locale)] = std::move(display_name);
            }
            tags.push_back(nlohmann::json {
                { "id", id },
                { "client_name", client_name },
                { "labels", std::move(labels) },
            });
        }

        nlohmann::json prefer_tag_ids = nlohmann::json::array();
        for (const std::string_view candidate : kPreferCandidateTagIds) {
            if (client_tags.by_id.contains(std::string(candidate))) {
                prefer_tag_ids.emplace_back(std::string(candidate));
            }
        }

        return nlohmann::json {
            { "available", true },
            { "source", is_base ? "base" : "global" },
            { "client_type", std::string(client_type) },
            { "tags", std::move(tags) },
            { "prefer_tag_ids", std::move(prefer_tag_ids) },
        };
    } catch (const std::exception& e) {
        spdlog::warn("构建公招 Tag 词典失败（降级 available=false）: client_type={}（{}）",
            client_type, e.what());
        return unavailable_snapshot(client_type);
    }
}

struct RecruitTagCatalog::Impl {
    Impl(std::filesystem::path dir, std::function<std::string()> provider)
        : resource_dir(std::move(dir))
        , client_type_provider(std::move(provider))
    {
    }

    struct CacheEntry {
        std::array<FileFingerprint, kLabelSources.size()> fingerprint;
        nlohmann::json snapshot;
    };

    std::filesystem::path resource_dir;
    std::function<std::string()> client_type_provider;
    std::mutex mutex;
    std::unordered_map<std::string, CacheEntry> cache;
};

RecruitTagCatalog::RecruitTagCatalog(std::filesystem::path resource_dir,
    std::function<std::string()> client_type_provider)
    : impl_(std::make_unique<Impl>(
          std::move(resource_dir), std::move(client_type_provider)))
{
}

RecruitTagCatalog::~RecruitTagCatalog() = default;

nlohmann::json RecruitTagCatalog::snapshot()
{
    std::string client_type;
    if (impl_->client_type_provider) {
        try {
            client_type = impl_->client_type_provider();
        } catch (...) {
            return unavailable_snapshot("");
        }
    }

    std::array<FileFingerprint, kLabelSources.size()> fingerprint;
    for (std::size_t i = 0; i < kLabelSources.size(); ++i) {
        fingerprint[i]
            = fingerprint_of(impl_->resource_dir / kLabelSources[i].relative_path);
    }

    std::lock_guard<std::mutex> lock(impl_->mutex);
    if (const auto it = impl_->cache.find(client_type); it != impl_->cache.end()) {
        if (it->second.fingerprint == fingerprint) {
            return it->second.snapshot;
        }
    }

    nlohmann::json built = build_recruit_tags_snapshot(impl_->resource_dir, client_type);
    if (impl_->cache.size() >= 8) {
        impl_->cache.clear();
    }
    impl_->cache[client_type] = Impl::CacheEntry { fingerprint, built };
    return built;
}

} // namespace maaweb::webui::resources
