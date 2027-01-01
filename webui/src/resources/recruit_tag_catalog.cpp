#include "resources/recruit_tag_catalog.h"
#include "util/file_io.h"
#include "util/path_encoding.h"

#include <spdlog/spdlog.h>

#include <array>
#include <map>
#include <mutex>
#include <unordered_map>
#include <utility>

namespace maaweb::webui::resources {

namespace {

    using TagTable = std::map<std::string, std::string, std::less<>>;

    struct LabelSource {
        std::string_view locale;
        std::string_view relative_path;
    };

    // 对齐 MaaWpfGui ClientDirectoryMapper + ClientType.ToCustomString()：
    // zh-tw -> txwy，en-us -> YoStarEN，ja-jp -> YoStarJP，ko-kr -> YoStarKR。
    constexpr std::array<LabelSource, 5> kLabelSources = { {
        { "zh-cn", "recruitment.json" },
        { "zh-tw", "global/txwy/resource/recruitment.json" },
        { "en-us", "global/YoStarEN/resource/recruitment.json" },
        { "ja-jp", "global/YoStarJP/resource/recruitment.json" },
        { "ko-kr", "global/YoStarKR/resource/recruitment.json" },
    } };

    std::filesystem::path label_source_path(const LabelSource& source)
    {
        return std::filesystem::path(source.relative_path);
    }

    // 只解析 recruitment.json 的 tags 对象（与 WPF DataHelper.ParseRecruit 一致，
    // 不要求 operators 字段存在），仅保留非空 key 与非空字符串 value。
    TagTable parse_tags_file(const std::filesystem::path& path)
    {
        TagTable table;
        const auto doc = util::read_json_file(path);
        if (!doc || !doc->is_object()) {
            return table;
        }
        const auto tags = doc->find("tags");
        if (tags == doc->end() || !tags->is_object()) {
            return table;
        }
        for (auto& [id, value] : tags->items()) {
            const auto* name = value.get_ptr<const std::string*>();
            if (!id.empty() && name && !name->empty()) {
                table.emplace(id, *name);
            }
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
        if (resource_dir.empty() || client_type.empty()) {
            return unavailable_snapshot(client_type);
        }

        const auto path = recruit_client_tags_relative_path(client_type);
        const auto client_tags = parse_tags_file(resource_dir / path);
        if (client_tags.empty()) {
            spdlog::warn("公招 Tag 词典不可用（客户端 recruitment.json 缺失或无有效 tags）: "
                         "client_type={} dir={}",
                client_type, util::path_to_utf8(resource_dir));
            return unavailable_snapshot(client_type);
        }

        // 客户端自身的语言直接使用 client_name，无需重读同一个文件。
        std::array<TagTable, kLabelSources.size()> label_tables;
        for (std::size_t i = 0; i < kLabelSources.size(); ++i) {
            if (label_source_path(kLabelSources[i]) != path) {
                label_tables[i] = parse_tags_file(resource_dir / label_source_path(kLabelSources[i]));
            }
        }

        nlohmann::json tags = nlohmann::json::array();
        for (const auto& [id, client_name] : client_tags) {
            nlohmann::json labels = nlohmann::json::object();
            for (std::size_t i = 0; i < kLabelSources.size(); ++i) {
                const auto found = label_tables[i].find(id);
                labels[std::string(kLabelSources[i].locale)]
                    = found == label_tables[i].end() ? client_name : found->second;
            }
            tags.push_back(nlohmann::json {
                { "id", id },
                { "client_name", client_name },
                { "labels", std::move(labels) },
            });
        }

        nlohmann::json prefer_tag_ids = nlohmann::json::array();
        for (const std::string_view candidate : kPreferCandidateTagIds) {
            if (client_tags.contains(candidate)) {
                prefer_tag_ids.emplace_back(std::string(candidate));
            }
        }

        return nlohmann::json {
            { "available", true },
            { "source", path == label_source_path(kLabelSources.front()) ? "base" : "global" },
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
        std::array<util::FileFingerprint, kLabelSources.size()> fingerprint;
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
    if (!impl_->client_type_provider) {
        return unavailable_snapshot("");
    }
    try {
        client_type = impl_->client_type_provider();
    } catch (...) {
        return unavailable_snapshot("");
    }
    if (client_type.empty() || impl_->resource_dir.empty()) {
        return unavailable_snapshot(client_type);
    }

    std::array<util::FileFingerprint, kLabelSources.size()> fingerprint;
    for (std::size_t i = 0; i < kLabelSources.size(); ++i) {
        fingerprint[i]
            = util::fingerprint_of(impl_->resource_dir / label_source_path(kLabelSources[i]));
    }

    std::lock_guard<std::mutex> lock(impl_->mutex);
    if (const auto it = impl_->cache.find(client_type);
        it != impl_->cache.end() && it->second.fingerprint == fingerprint) {
        return it->second.snapshot;
    }

    nlohmann::json built = build_recruit_tags_snapshot(impl_->resource_dir, client_type);
    impl_->cache[client_type] = Impl::CacheEntry { fingerprint, built };
    return built;
}

} // namespace maaweb::webui::resources
