#include "resources/operator_catalog.h"
#include "resources/file_fingerprint.h"

#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <array>
#include <fstream>
#include <mutex>
#include <string_view>
#include <unordered_set>
#include <utility>

namespace maaweb::webui::resources {

namespace {
    namespace fs = std::filesystem;
    using Json = nlohmann::json;

    // 对齐 MaaWpfGui DataHelper.Operators。预备干员等也有职业和头像。
    constexpr std::array<std::string_view, 8> kProfessions {
        "CASTER", "MEDIC", "PIONEER", "SNIPER", "SPECIAL", "SUPPORT", "TANK", "WARRIOR"
    };
    constexpr std::array<std::string_view, 30> kVirtualOperators {
        "char_504_rguard", "char_505_rcast", "char_506_rmedic", "char_507_rsnipe",
        "char_508_aguard", "char_509_acast", "char_510_amedic", "char_511_asnipe",
        "char_512_aprot", "char_513_apionr", "char_514_rdfend", "char_600_cpione",
        "char_601_cguard", "char_602_cdfend", "char_603_csnipe", "char_604_ccast",
        "char_605_cmedic", "char_606_csuppo", "char_607_cspec", "char_608_acpion",
        "char_609_acguad", "char_610_acfend", "char_611_acnipe", "char_612_accast",
        "char_613_acmedc", "char_614_acsupo", "char_615_acspec", "char_616_pithst",
        "char_617_sharp2", "char_618_acrbot"
    };

    struct Translation {
        const char* client;
        const char* locale;
        const char* field;
    };
    constexpr Translation kTranslations[] = {
        { "txwy", "zh-tw", "name_tw" },
        { "YoStarEN", "en-us", "name_en" },
        { "YoStarJP", "ja-jp", "name_jp" },
        { "YoStarKR", "ko-kr", "name_kr" },
    };

    std::string text(const Json& item, const char* key)
    {
        const auto it = item.find(key);
        return it != item.end() && it->is_string() ? it->get<std::string>() : "";
    }

    Json read_operators(const fs::path& path, const std::string& client)
    {
        Json rows = Json::array();
        std::ifstream in(path, std::ios::binary);
        if (!in) {
            return rows;
        }
        const auto doc = Json::parse(in, nullptr, false);
        const auto chars = doc.find("chars");
        if (chars == doc.end() || !chars->is_object()) {
            return rows;
        }
        for (const auto& [id, item] : chars->items()) {
            if (!id.starts_with("char_") || id.size() <= 5 || !item.is_object()
                || id.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_")
                    != std::string::npos
                || std::ranges::find(kVirtualOperators, id) != kVirtualOperators.end()) {
                continue;
            }
            const auto name = text(item, "name");
            const auto profession = text(item, "profession");
            const auto rarity = item.find("rarity");
            if (name.find_first_not_of(" \t\r\n") == std::string::npos
                || std::ranges::find(kProfessions, profession) == kProfessions.end()
                || rarity == item.end() || !rarity->is_number_integer() || *rarity < 1 || *rarity > 6) {
                continue;
            }
            Json labels { { "zh-cn", name } };
            std::string client_name = name;
            bool available = true;
            for (const auto& [type, locale, field] : kTranslations) {
                auto label = text(item, field);
                if (label.empty()) {
                    label = name;
                }
                if (client == type) {
                    client_name = label;
                    const auto flag = item.find(std::string(field) + "_unavailable");
                    available = flag == item.end() || *flag != true;
                }
                labels[locale] = std::move(label);
            }
            const auto index = item.find("sortIndex");
            const bool promoted = id == "char_1001_amiya2" || id == "char_1037_amiya3";
            rows.push_back({
                { "id", id },
                { "canonical_id", promoted ? "char_002_amiya" : id },
                { "name", name },
                { "client_name", client_name },
                { "labels", std::move(labels) },
                { "profession", profession },
                { "rarity", *rarity },
                { "sub_profession", text(item, "subProfessionId") },
                { "position", text(item, "position") },
                { "sort_index", index != item.end() && index->is_number_integer() ? *index : Json(0) },
                { "available_in_client", available },
            });
        }
        // chars 是按 ID 排序的对象；同 sortIndex 保持 ID 顺序。
        std::stable_sort(rows.begin(), rows.end(), [](const Json& a, const Json& b) {
            return a.at("sort_index") < b.at("sort_index");
        });
        return rows;
    }

    bool is_avatar_file(const fs::path& path)
    {
        std::error_code ec;
        return fs::is_regular_file(fs::symlink_status(path, ec));
    }
} // namespace

struct OperatorCatalog::Impl {
    fs::path root;
    std::function<std::string()> client_type_provider;
    std::mutex mutex;
    std::optional<FileFingerprint> data;
    std::string client = "Official";
    Json rows = Json::array();
    std::unordered_set<std::string> ids;
    std::optional<fs::file_time_type> avatar_mtime;

    fs::path avatar_dir() const { return root / "template" / "avatar"; }

    void refresh(const std::string& type)
    {
        if (root.empty()) {
            return;
        }
        const auto path = root / "battle_data.json";
        const auto next = fingerprint_of(path);
        if (next == data && client == type) {
            return;
        }
        rows = next.exists ? read_operators(path, type) : Json::array();
        if (rows.empty()) {
            spdlog::warn("干员目录不可用：battle_data.json 缺失或无有效干员");
        }
        ids.clear();
        for (const auto& row : rows) {
            ids.insert(row.at("id").get<std::string>());
        }
        client = type;
        data = next;
        avatar_mtime.reset();
    }

    void refresh_avatars()
    {
        if (rows.empty()) {
            return;
        }
        const auto dir = avatar_dir();
        std::error_code ec;
        const auto mtime = fs::last_write_time(dir, ec);
        if (!ec && mtime == avatar_mtime) {
            return;
        }
        for (auto& row : rows) {
            row["has_avatar"] = !ec && is_avatar_file(dir / (row.at("id").get<std::string>() + ".png"));
        }
        avatar_mtime = mtime;
    }
};

OperatorCatalog::OperatorCatalog(fs::path resource_dir, std::function<std::string()> provider)
    : impl_(std::make_unique<Impl>())
{
    impl_->root = std::move(resource_dir);
    impl_->client_type_provider = std::move(provider);
}

OperatorCatalog::~OperatorCatalog() = default;

Json OperatorCatalog::snapshot()
{
    const auto client = impl_->client_type_provider();
    std::lock_guard lock(impl_->mutex);
    impl_->refresh(client);
    impl_->refresh_avatars();
    const bool available = !impl_->rows.empty();
    return { { "available", available }, { "source", available ? "base" : "none" },
        { "client_type", client }, { "operators", impl_->rows } };
}

std::optional<std::string> OperatorCatalog::avatar(const std::string& id)
{
    {
        std::lock_guard lock(impl_->mutex);
        // 各客户端共享同一组 ID，取图不需要读取配置。
        impl_->refresh(impl_->client);
        if (!impl_->ids.contains(id)) {
            return std::nullopt;
        }
    }
    const auto path = impl_->avatar_dir() / (id + ".png");
    if (!is_avatar_file(path)) {
        return std::nullopt;
    }
    std::error_code ec;
    const auto size = fs::file_size(path, ec);
    constexpr std::string_view signature = "\x89PNG\r\n\x1a\n";
    if (ec || size <= signature.size() || size > 4 * 1024 * 1024) {
        return std::nullopt;
    }
    std::ifstream in(path, std::ios::binary);
    std::string bytes(size, '\0');
    if (!in.read(bytes.data(), static_cast<std::streamsize>(size)) || !bytes.starts_with(signature)) {
        return std::nullopt;
    }
    return bytes;
}

} // namespace maaweb::webui::resources
