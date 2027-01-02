#include "resources/infrast_plan_store.h"

#include "util/file_io.h"
#include "util/path_encoding.h"

#include <spdlog/spdlog.h>

#include <algorithm>
#include <cctype>
#include <random>
#include <system_error>
#include <utility>

namespace maaweb::webui::resources {

namespace {

    using Json = nlohmann::json;
    namespace fs = std::filesystem;

    constexpr std::string_view kBuiltinSource = "builtin";
    constexpr std::string_view kImportedSource = "imported";

    constexpr std::string_view kNotFound = "infrast_plan_not_found";
    constexpr std::string_view kOutOfScope = "infrast_plan_out_of_scope";
    constexpr std::string_view kInvalid = "invalid_infrast_plan";
    constexpr std::string_view kTooLarge = "infrast_plan_too_large";

    bool valid_filename(std::string_view name)
    {
        if (name.size() <= 5 || name.size() > 255 || name.starts_with('.')
            || name.find_first_of("/\\:*?\"<>|") != name.npos
            || std::ranges::any_of(name, [](unsigned char c) { return c < 32 || c == 127; })) {
            return false;
        }
        return std::ranges::equal(name.substr(name.size() - 5), std::string_view(".json"),
            [](unsigned char a, char b) { return std::tolower(a) == b; });
    }

    // 导入文件名由 daemon 分配：32 位小写十六进制 + .json。
    bool generated_filename(std::string_view name)
    {
        return name.size() == 37 && name.ends_with(".json")
            && name.substr(0, 32).find_first_not_of("0123456789abcdef") == name.npos;
    }

    bool valid_name_for(std::string_view source, std::string_view name)
    {
        return source == kImportedSource ? generated_filename(name) : valid_filename(name);
    }

    // MaaWpfGui InfrastTaskUserControlModel.DefaultInfrastList 的五个内置预设。
    struct PresetLabel {
        std::string_view filename;
        std::string_view key;
    };
    constexpr PresetLabel kPresetLabels[] = {
        { "153_layout_3_times_a_day.json", "Infrast.Preset.153Time3" },
        { "153_layout_4_times_a_day.json", "Infrast.Preset.153Time4" },
        { "243_layout_3_times_a_day.json", "Infrast.Preset.243Time3" },
        { "243_layout_4_times_a_day.json", "Infrast.Preset.243Time4" },
        { "333_layout_for_Orundum_3_times_a_day.json", "Infrast.Preset.333Time3" },
    };

    Json preset_label_key(std::string_view source, std::string_view filename)
    {
        if (source != kBuiltinSource) {
            return nullptr;
        }
        for (const auto& preset : kPresetLabels) {
            if (preset.filename == filename) {
                return std::string(preset.key);
            }
        }
        return nullptr;
    }

    // 内置目录允许是用户资源布局里的符号链接；导入目录由 daemon 自有，拒绝符号链接。
    bool usable_dir(const fs::path& dir, bool allow_symlink)
    {
        if (dir.empty()) {
            return false;
        }
        std::error_code ec;
        const auto status = allow_symlink ? fs::status(dir, ec) : fs::symlink_status(dir, ec);
        return !ec && fs::is_directory(status);
    }

    // 缺省或 null 视为未设置；存在时必须是长度受限的字符串。失败返回字段名。
    std::optional<std::string> optional_text(const Json& obj, const char* key,
        std::size_t max_bytes, std::optional<std::string>& out)
    {
        const auto it = obj.find(key);
        if (it == obj.end() || it->is_null()) {
            out.reset();
            return std::nullopt;
        }
        if (!it->is_string()) {
            return std::string(key);
        }
        const auto& text = it->get_ref<const std::string&>();
        if (text.size() > max_bytes) {
            return std::string(key);
        }
        out = text;
        return std::nullopt;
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

    Json text_or_null(const std::optional<std::string>& text)
    {
        return text ? Json(*text) : Json(nullptr);
    }

    Json plan_summary(std::string_view source, std::string_view filename,
        std::string_view display_name, const InfrastPlanDocument& doc)
    {
        Json rows = Json::array();
        for (const auto& plan : doc.plans) {
            Json period = Json::array();
            for (const auto& range : plan.period) {
                period.push_back(Json::array({ range.start, range.end }));
            }
            rows.push_back({
                { "index", plan.index },
                { "name", text_or_null(plan.name) },
                { "description", text_or_null(plan.description) },
                { "description_post", text_or_null(plan.description_post) },
                { "period", std::move(period) },
            });
        }
        const auto stem = display_name.substr(0, display_name.size() - 5);
        const bool has_title = doc.title && !doc.title->empty();
        return {
            { "id", std::string(source) + "/" + std::string(filename) },
            { "source", std::string(source) },
            { "filename", std::string(display_name) },
            { "label_key", preset_label_key(source, filename) },
            { "name", has_title ? *doc.title : std::string(stem) },
            { "title", text_or_null(doc.title) },
            { "description", text_or_null(doc.description) },
            { "plan_count", doc.plans.size() },
            { "plans", std::move(rows) },
        };
    }

    InfrastPlanError invalid_field(std::string field)
    {
        return { std::string(kInvalid), std::move(field), "invalid_field" };
    }

} // namespace

bool valid_infrast_plan_filename(std::string_view name)
{
    return valid_filename(name);
}

bool valid_hhmm(std::string_view text, std::string& normalized)
{
    const auto colon = text.find(':');
    if (colon == std::string_view::npos || colon == 0 || colon > 2 || text.size() != colon + 3) {
        return false;
    }
    const auto digits = [](std::string_view part) {
        return std::ranges::all_of(part, [](unsigned char c) { return c >= '0' && c <= '9'; });
    };
    const auto hour = text.substr(0, colon);
    const auto minute = text.substr(colon + 1);
    if (!digits(hour) || !digits(minute)) {
        return false;
    }
    int hours = 0;
    for (const char ch : hour) {
        hours = hours * 10 + (ch - '0');
    }
    int minutes = 0;
    for (const char ch : minute) {
        minutes = minutes * 10 + (ch - '0');
    }
    if (hours > 23 || minutes > 59) {
        return false;
    }
    normalized = colon == 1 ? "0" + std::string(text) : std::string(text);
    return true;
}

std::optional<InfrastPlanId> parse_infrast_plan_id(std::string_view id)
{
    const auto slash = id.find('/');
    if (slash == std::string_view::npos) {
        return std::nullopt;
    }
    const auto source = id.substr(0, slash);
    const auto name = id.substr(slash + 1);
    if (source != kBuiltinSource && source != kImportedSource) {
        return std::nullopt;
    }
    if (name.find('/') != std::string_view::npos || !valid_name_for(source, name)) {
        return std::nullopt;
    }
    return InfrastPlanId { std::string(source), std::string(name) };
}

std::optional<InfrastPlanDocument> parse_infrast_plan(std::string_view bytes, InfrastPlanError& error)
{
    error = { };
    if (bytes.size() > kInfrastPlanMaxBytes) {
        error.code = std::string(kTooLarge);
        return std::nullopt;
    }
    if (bytes.find('\0') != std::string_view::npos) {
        error = { std::string(kInvalid), "", "invalid_json" };
        return std::nullopt;
    }
    // 限制嵌套深度，避免后续序列化和 core 解析递归过深。
    bool too_deep = false;
    const auto limit_depth = [&](int depth, Json::parse_event_t, Json&) {
        if (depth > kInfrastPlanMaxDepth) {
            too_deep = true;
        }
        return !too_deep;
    };
    auto doc = Json::parse(bytes, limit_depth, false);
    if (too_deep) {
        error = { std::string(kInvalid), "", "too_deep" };
        return std::nullopt;
    }
    if (!doc.is_object()) {
        error = { std::string(kInvalid), "",
            doc.is_discarded() ? "invalid_json" : "expected_object" };
        return std::nullopt;
    }

    InfrastPlanDocument out;
    out.document = std::move(doc);
    if (const auto failure
        = optional_text(out.document, "title", kInfrastPlanMaxTitleBytes, out.title)) {
        error = invalid_field("/" + *failure);
        return std::nullopt;
    }
    if (const auto failure
        = optional_text(out.document, "description", kInfrastPlanMaxTextBytes, out.description)) {
        error = invalid_field("/" + *failure);
        return std::nullopt;
    }

    const auto plans = out.document.find("plans");
    if (plans == out.document.end() || !plans->is_array() || plans->empty()
        || plans->size() > kInfrastPlanMaxPlans) {
        error = invalid_field("/plans");
        return std::nullopt;
    }
    out.plans.reserve(plans->size());
    for (std::size_t i = 0; i < plans->size(); ++i) {
        const auto& plan = (*plans)[i];
        const auto base = "/plans/" + std::to_string(i);
        if (!plan.is_object()) {
            error = invalid_field(base);
            return std::nullopt;
        }
        InfrastPlanEntry entry;
        entry.index = i;
        if (const auto failure = optional_text(plan, "name", kInfrastPlanMaxTextBytes, entry.name)) {
            error = invalid_field(base + "/" + *failure);
            return std::nullopt;
        }
        if (const auto failure
            = optional_text(plan, "description", kInfrastPlanMaxTextBytes, entry.description)) {
            error = invalid_field(base + "/" + *failure);
            return std::nullopt;
        }
        if (const auto failure = optional_text(plan, "description_post", kInfrastPlanMaxTextBytes,
                entry.description_post)) {
            error = invalid_field(base + "/" + *failure);
            return std::nullopt;
        }
        const auto period = plan.find("period");
        if (period != plan.end() && !period->is_null()) {
            if (!period->is_array() || period->size() > kInfrastPlanMaxPeriods) {
                error = invalid_field(base + "/period");
                return std::nullopt;
            }
            for (std::size_t j = 0; j < period->size(); ++j) {
                const auto& range = (*period)[j];
                const auto path = base + "/period/" + std::to_string(j);
                if (!range.is_array() || range.size() != 2 || !range[0].is_string()
                    || !range[1].is_string()) {
                    error = invalid_field(path);
                    return std::nullopt;
                }
                InfrastPlanPeriod slot;
                if (!valid_hhmm(range[0].get_ref<const std::string&>(), slot.start)
                    || !valid_hhmm(range[1].get_ref<const std::string&>(), slot.end)
                    || slot.start > slot.end) {
                    error = invalid_field(path);
                    return std::nullopt;
                }
                entry.period.push_back(std::move(slot));
            }
        }
        out.plans.push_back(std::move(entry));
    }
    return out;
}

InfrastPlanStore::InfrastPlanStore(std::filesystem::path resource_dir, std::filesystem::path data_dir)
    : builtin_dir_(resource_dir.empty() ? std::filesystem::path { }
                                        : resource_dir / "custom_infrast")
    , imported_dir_(data_dir.empty() ? std::filesystem::path { } : data_dir / "infrast")
{
}

std::string InfrastPlanStore::display_filename(std::string_view source,
    std::string_view filename) const
{
    if (source != kImportedSource || !generated_filename(filename)) {
        return std::string(filename);
    }
    const auto meta_dir = imported_dir_ / ".meta";
    if (!usable_dir(meta_dir, /*allow_symlink=*/false)) {
        return std::string(filename);
    }
    const std::string stem(filename.substr(0, filename.size() - 5));
    const auto meta_path = meta_dir / (stem + ".json");
    std::error_code ec;
    if (!fs::is_regular_file(fs::symlink_status(meta_path, ec)) || ec) {
        return std::string(filename);
    }
    const auto meta = util::read_json_file(meta_path, 8ULL * 1024);
    if (!meta || !meta->is_object()) {
        return std::string(filename);
    }
    const auto it = meta->find("filename");
    if (it == meta->end() || !it->is_string()
        || !valid_filename(it->get_ref<const std::string&>())) {
        return std::string(filename);
    }
    return it->get<std::string>();
}

void InfrastPlanStore::write_display_filename(std::string_view physical,
    std::string_view original) const
{
    if (imported_dir_.empty() || !generated_filename(physical)) {
        return;
    }
    const auto meta_dir = imported_dir_ / ".meta";
    std::error_code ec;
    fs::create_directories(meta_dir, ec);
    if (ec || !usable_dir(meta_dir, /*allow_symlink=*/false)) {
        spdlog::warn("基建方案展示元数据目录不可用，已保留生成文件名: dir={}",
            util::path_to_utf8(meta_dir));
        return;
    }
    const std::string stem(physical.substr(0, physical.size() - 5));
    const auto meta_path = meta_dir / (stem + ".json");
    const auto payload = Json { { "filename", std::string(original) } }.dump();
    std::string write_error;
    if (!util::write_atomic_bytes(meta_path, payload, write_error)) {
        spdlog::warn("基建方案展示元数据写入失败，已保留生成文件名: file={}（{}）",
            util::path_to_utf8(meta_path), write_error);
    }
}

std::filesystem::path InfrastPlanStore::dir_for(std::string_view source) const
{
    return source == kImportedSource ? imported_dir_ : builtin_dir_;
}

bool InfrastPlanStore::usable(std::string_view source) const
{
    return source == kImportedSource ? usable_dir(imported_dir_, /*allow_symlink=*/false)
                                     : usable_dir(builtin_dir_, /*allow_symlink=*/true);
}

std::optional<InfrastPlanDocument> InfrastPlanStore::load(std::string_view source,
    std::string_view filename, InfrastPlanError& error) const
{
    error = { };
    if (!usable(source)) {
        error.code = std::string(kNotFound);
        return std::nullopt;
    }
    const auto path = dir_for(source) / std::string(filename);
    std::error_code ec;
    // 只接受普通文件：符号链接、目录与管道一律拒绝，读取不会越出受控目录。
    if (!fs::is_regular_file(fs::symlink_status(path, ec)) || ec) {
        error.code = std::string(kNotFound);
        return std::nullopt;
    }
    const auto size = fs::file_size(path, ec);
    if (ec) {
        error.code = std::string(kNotFound);
        return std::nullopt;
    }
    if (size > kInfrastPlanMaxBytes) {
        error.code = std::string(kTooLarge);
        return std::nullopt;
    }
    const auto bytes = util::read_file_bytes(path, kInfrastPlanMaxBytes);
    if (!bytes) {
        error.code = std::string(kNotFound);
        return std::nullopt;
    }
    return parse_infrast_plan(*bytes, error);
}

std::optional<InfrastPlanId> InfrastPlanStore::legacy_id(std::string_view value) const
{
    const auto path = util::utf8_to_path(value);
    if (!path.is_absolute()) {
        return std::nullopt;
    }
    const auto name = util::path_to_utf8(path.filename());
    const auto parent = path.parent_path();
    if (parent.empty() || name.empty()) {
        return std::nullopt;
    }
    std::error_code parent_ec;
    if (!fs::is_directory(parent, parent_ec) || parent_ec) {
        return std::nullopt;
    }
    for (const auto source : { kBuiltinSource, kImportedSource }) {
        if (!usable(source)) {
            continue;
        }
        // 按目录身份比较，兼容大小写不敏感文件系统与冗余分隔符。
        std::error_code ec;
        if (!fs::equivalent(parent, dir_for(source), ec) || ec) {
            continue;
        }
        if (!valid_name_for(source, name)) {
            return std::nullopt;
        }
        return InfrastPlanId { std::string(source), name };
    }
    return std::nullopt;
}

nlohmann::json InfrastPlanStore::snapshot() const
{
    Json plans = Json::array();
    for (const auto source : { kBuiltinSource, kImportedSource }) {
        if (!usable(source)) {
            continue;
        }
        std::vector<std::pair<std::string, Json>> rows;
        std::error_code ec;
        for (fs::directory_iterator it(dir_for(source), ec), end; !ec && it != end; it.increment(ec)) {
            const auto name = util::path_to_utf8(it->path().filename());
            if (!valid_name_for(source, name)) {
                continue;
            }
            InfrastPlanError error;
            const auto doc = load(source, name, error);
            if (!doc) {
                spdlog::warn("基建方案不可用，已跳过: source={} file={} code={} field={} reason={}",
                    source, name, error.code, error.field, error.reason);
                continue;
            }
            const auto display = display_filename(source, name);
            rows.emplace_back(name, plan_summary(source, name, display, *doc));
        }
        if (ec) {
            spdlog::warn("枚举基建方案目录失败: source={} dir={}（{}）", source,
                util::path_to_utf8(dir_for(source)), ec.message());
        }
        // directory_iterator 顺序不保证，按文件名排序保证响应确定。
        std::ranges::sort(rows, [](const auto& lhs, const auto& rhs) {
            return lhs.first < rhs.first;
        });
        for (auto& [name, row] : rows) {
            plans.push_back(std::move(row));
        }
    }
    return {
        { "available", !plans.empty() },
        { "resource_dir", usable(kBuiltinSource) },
        { "plans", std::move(plans) },
    };
}

std::optional<nlohmann::json> InfrastPlanStore::detail(std::string_view id) const
{
    const auto parsed = parse_infrast_plan_id(id);
    if (!parsed) {
        return std::nullopt;
    }
    InfrastPlanError error;
    const auto doc = load(parsed->source, parsed->filename, error);
    if (!doc) {
        spdlog::warn("基建方案详情不可用: id={} code={} field={} reason={}", id, error.code,
            error.field, error.reason);
        return std::nullopt;
    }
    return Json {
        { "id", parsed->id() },
        { "source", parsed->source },
        { "filename", display_filename(parsed->source, parsed->filename) },
        { "document", doc->document },
    };
}

InfrastPlanImport InfrastPlanStore::import_plan(std::string_view filename,
    std::string_view content) const
{
    InfrastPlanImport result;
    if (!valid_filename(filename)) {
        result.error = "invalid_infrast_filename";
        return result;
    }
    InfrastPlanError error;
    const auto doc = parse_infrast_plan(content, error);
    if (!doc) {
        result.error = error.code;
        result.field = error.field;
        result.reason = error.reason;
        return result;
    }
    // 统一序列化，确保 core 和校验器看到相同的字节。
    std::string bytes = doc->document.dump();
    if (bytes.size() > kInfrastPlanMaxBytes) {
        result.error = std::string(kTooLarge);
        return result;
    }
    if (imported_dir_.empty()) {
        result.error = "infrast_plan_write_failed";
        return result;
    }
    std::error_code ec;
    fs::create_directories(imported_dir_, ec);
    if (ec || !usable(kImportedSource)) {
        spdlog::warn("基建方案导入目录不可用: {}", util::path_to_utf8(imported_dir_));
        result.error = "infrast_plan_write_failed";
        return result;
    }
    for (int attempt = 0; attempt < 8; ++attempt) {
        const auto name = new_filename();
        const auto path = imported_dir_ / name;
        if (fs::symlink_status(path, ec).type() != fs::file_type::not_found) {
            continue; // 不覆盖任何既有文件
        }
        std::string write_error;
        if (!util::write_atomic_bytes(path, bytes, write_error)) {
            spdlog::warn("基建方案保存失败: {}", write_error);
            result.error = "infrast_plan_write_failed";
            return result;
        }
        write_display_filename(name, filename);
        result.summary = plan_summary(kImportedSource, name, filename, *doc);
        return result;
    }
    result.error = "infrast_plan_write_failed";
    return result;
}

InfrastPlanResolve InfrastPlanStore::resolve(std::string_view filename_or_id) const
{
    InfrastPlanResolve result;
    auto id = parse_infrast_plan_id(filename_or_id);
    if (!id) {
        id = legacy_id(filename_or_id);
        if (!id) {
            result.error = std::string(kOutOfScope);
            return result;
        }
    }
    InfrastPlanError error;
    auto doc = load(id->source, id->filename, error);
    if (!doc) {
        result.error = error.code == kNotFound ? std::string(kNotFound) : std::string(kInvalid);
        return result;
    }
    const auto path = dir_for(id->source) / id->filename;
    std::error_code ec;
    const auto absolute = fs::absolute(path, ec);
    result.target = { id->id(), util::path_to_utf8(ec ? path : absolute), doc->plans.size(),
        std::move(doc->plans) };
    return result;
}

} // namespace maaweb::webui::resources
