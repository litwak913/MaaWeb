#include "config/config_store.h"

#include "tasks/task_queue.h"

#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#include <cctype>
#include <fstream>
#include <iterator>
#include <mutex>
#include <random>
#include <string_view>
#include <system_error>
#include <utility>

namespace maaweb::webui::config {

namespace {

    // Q3：访问 token = 32 位十六进制（16 字节 CSPRNG）。std::random_device 在
    // Linux(libstdc++) 读 /dev/urandom、MSVC 走 BCryptGenRandom，目标平台均为 CSPRNG。
    std::string generate_token()
    {
        static constexpr char kHex[] = "0123456789abcdef";
        std::random_device device;
        std::string token;
        token.reserve(32);
        for (int word = 0; word < 4; ++word) {
            const unsigned value = device();
            for (int shift = 28; shift >= 0; shift -= 4) {
                token.push_back(kHex[(value >> shift) & 0xF]);
            }
        }
        return token;
    }

    // Q14a：首建完整骨架——字段即 001 schema 草案，文件自文档
    nlohmann::json make_skeleton(const std::string& token)
    {
        return nlohmann::json {
            { "version", kSchemaVersion },
            { "listen", { { "host", "127.0.0.1" }, { "port", 9527 }, { "token", token } } },
            { "game", { { "client_type", std::string(kDefaultClientType) } } },
            { "connection",
                { { "adb_path", "" },
                    { "address", "" },
                    { "touch_mode", "adb" } } },
            { "task_queue", nlohmann::json::array() },
            { "gui", nlohmann::json::object() },
        };
    }

    std::string trim_copy(std::string_view input)
    {
        std::size_t begin = 0;
        while (begin < input.size()
            && std::isspace(static_cast<unsigned char>(input[begin]))) {
            ++begin;
        }
        std::size_t end = input.size();
        while (end > begin && std::isspace(static_cast<unsigned char>(input[end - 1]))) {
            --end;
        }
        return std::string(input.substr(begin, end - begin));
    }

    std::optional<std::string> trimmed_valid_client_type(const nlohmann::json& object,
        const char* key)
    {
        const auto it = object.find(key);
        if (it == object.end() || !it->is_string()) {
            return std::nullopt;
        }
        std::string value = trim_copy(it->get_ref<const std::string&>());
        if (!is_valid_client_type(value)) {
            return std::nullopt;
        }
        return value;
    }

    // listen 字段读取与校验同源（启动读取 / PUT 校验共用一份判定）
    std::optional<ListenSpec> parse_listen(const nlohmann::json& listen)
    {
        if (!listen.is_object())
            return std::nullopt;
        const auto host = listen.find("host");
        const auto port = listen.find("port");
        if (host == listen.end() || !host->is_string() || host->get_ref<const std::string&>().empty())
            return std::nullopt;
        if (port == listen.end() || !port->is_number_integer())
            return std::nullopt;
        const long long value = port->get<long long>();
        if (value < 1 || value > 65535)
            return std::nullopt;
        return ListenSpec { host->get_ref<const std::string&>(), static_cast<int>(value) };
    }

    // version 校验（001 迁移策略）：不识别即拒启。校验失败信息自足（含实际值与支持值），
    // 启动拒启与 PUT 400 共用；unsupported 区分"缺字段/非整数"与"整数但不支持"。
    struct VersionCheck {
        bool ok = true;
        bool unsupported = false;
        long long actual = 0;
        std::string detail;
    };

    VersionCheck check_version(const nlohmann::json& doc)
    {
        VersionCheck result;
        const auto version = doc.find("version");
        if (version == doc.end() || !version->is_number_integer()) {
            result.ok = false;
            result.detail = "version 字段缺失或非整数（应为 " + std::to_string(kSchemaVersion) + "）";
            return result;
        }
        const long long value = version->get<long long>();
        if (value != kSchemaVersion) {
            result.ok = false;
            result.unsupported = true;
            result.actual = value;
            result.detail = "不支持的配置版本 " + std::to_string(value)
                + "（当前支持: " + std::to_string(kSchemaVersion) + "）";
        }
        return result;
    }

    // 启动装载对 listen 的最低约束：显式非 object 且非 null 拒绝（否则补写 token 触发 type_error）；
    // 缺失或 null 由后续补齐默认 host/port 骨架。
    std::optional<std::string> check_startup_listen(const nlohmann::json& doc)
    {
        const auto listen = doc.find("listen");
        if (listen == doc.end() || listen->is_null() || listen->is_object()) {
            return std::nullopt;
        }
        return "listen 字段必须为 JSON object（缺失或 null 时使用默认监听）";
    }

    std::optional<nlohmann::json> read_json_object_file(
        const std::filesystem::path& path, std::string& error)
    {
        std::ifstream in { path, std::ios::binary };
        if (!in) {
            error = "无法打开（" + path.string() + "）";
            return std::nullopt;
        }
        const std::string content { std::istreambuf_iterator<char> { in }, std::istreambuf_iterator<char> { } };
        nlohmann::json parsed = nlohmann::json::parse(content, nullptr, /*allow_exceptions=*/false);
        if (parsed.is_discarded()) {
            error = "JSON 解析失败（" + path.string() + "）";
            return std::nullopt;
        }
        if (!parsed.is_object()) {
            error = "顶层不是 JSON object（" + path.string() + "）";
            return std::nullopt;
        }
        return std::optional<nlohmann::json> { std::move(parsed) };
    }

    ApplyResult make_apply_error(int status, std::string code, nlohmann::json params,
        std::string detail)
    {
        ApplyResult result;
        result.status = status;
        result.code = std::move(code);
        result.params = std::move(params);
        result.error = std::move(detail);
        return result;
    }

} // namespace

// ---- 纯函数：三层优先级合并 ----

std::optional<ListenSpec> doc_listen(const nlohmann::json& doc)
{
    if (!doc.is_object())
        return std::nullopt;
    const auto listen = doc.find("listen");
    if (listen == doc.end())
        return std::nullopt;
    return parse_listen(*listen);
}

std::string doc_token(const nlohmann::json& doc)
{
    if (!doc.is_object())
        return { };
    const auto listen = doc.find("listen");
    if (listen == doc.end() || !listen->is_object())
        return { };
    const auto token = listen->find("token");
    if (token == listen->end() || !token->is_string())
        return { };
    return token->get_ref<const std::string&>();
}

bool is_valid_client_type(std::string_view value)
{
    return value == "Official" || value == "Bilibili" || value == "YoStarEN"
        || value == "YoStarJP" || value == "YoStarKR" || value == "txwy";
}

std::string doc_client_type(const nlohmann::json& doc)
{
    if (!doc.is_object()) {
        return std::string(kDefaultClientType);
    }
    if (const auto game = doc.find("game");
        game != doc.end() && game->is_object()) {
        if (auto value = trimmed_valid_client_type(*game, "client_type")) {
            return *value;
        }
    }
    // 旧配置过渡：仅在 game.client_type 缺失/非法时回退读取 connection.client_type。
    if (const auto connection = doc.find("connection");
        connection != doc.end() && connection->is_object()) {
        if (auto value = trimmed_valid_client_type(*connection, "client_type")) {
            return *value;
        }
    }
    return std::string(kDefaultClientType);
}

ApplyResult validate_config(const nlohmann::json& body)
{
    // ---- 校验（Q4a 严格 schema；未知字段放行透传，Q7）----
    // 校验顺序固定：object → version → listen → token → game → task_queue。
    if (!body.is_object()) {
        return make_apply_error(400, "config_not_object", nlohmann::json::object(),
            "配置必须为 JSON object");
    }
    const VersionCheck version_check = check_version(body);
    if (!version_check.ok) {
        if (version_check.unsupported) {
            return make_apply_error(400, "config_version_unsupported",
                nlohmann::json {
                    { "version", version_check.actual },
                    { "supported", kSchemaVersion },
                },
                version_check.detail);
        }
        return make_apply_error(400, "config_version_invalid",
            nlohmann::json { { "supported", kSchemaVersion } }, version_check.detail);
    }
    const auto listen = body.find("listen");
    if (listen == body.end() || !listen->is_object()) {
        return make_apply_error(400, "config_listen_missing", nlohmann::json::object(),
            "缺少 listen object（host/port/token）");
    }
    if (!parse_listen(*listen)) {
        return make_apply_error(400, "config_listen_invalid", nlohmann::json::object(),
            "listen 字段无效（host 需非空字符串，port 需 1-65535 整数）");
    }
    const auto token = listen->find("token");
    if (token != listen->end() && !token->is_string()) {
        return make_apply_error(400, "config_token_invalid", nlohmann::json::object(),
            "listen.token 必须为字符串");
    }

    if (const auto game = body.find("game"); game != body.end()) {
        if (!game->is_object()) {
            return make_apply_error(400, "config_game_invalid", nlohmann::json::object(),
                "game 字段必须为 JSON object");
        }
        if (const auto client_type = game->find("client_type"); client_type != game->end()) {
            if (!client_type->is_string()
                || !is_valid_client_type(client_type->get_ref<const std::string&>())) {
                return make_apply_error(400, "config_client_type_invalid",
                    nlohmann::json::object(),
                    "game.client_type 取值无效（Official/Bilibili/YoStarEN/YoStarJP/YoStarKR/txwy）");
            }
        }
    }

    if (const auto task_queue = body.find("task_queue"); task_queue != body.end()) {
        if (!task_queue->is_array()) {
            return make_apply_error(400, "invalid_task_queue", nlohmann::json::object(),
                "task_queue 必须为 JSON 数组");
        }
        const tasks::QueueValidation validation = tasks::validate_task_queue(*task_queue);
        if (!validation.ok) {
            return make_apply_error(400, "invalid_task_entry",
                nlohmann::json {
                    { "index", validation.index },
                    { "field", validation.field },
                    { "reason", validation.reason },
                },
                "task_queue 条目无效: index=" + std::to_string(validation.index)
                    + " field=" + validation.field + " reason=" + validation.reason);
        }
    }

    ApplyResult ok;
    ok.ok = true;
    ok.status = 200;
    return ok;
}

ListenSpec resolve_listen(const std::optional<ListenSpec>& cli, const nlohmann::json& doc)
{
    if (cli)
        return *cli;
    return doc_listen(doc).value_or(kDefaultListen);
}

std::string resolve_token(const std::string& cli, const nlohmann::json& doc)
{
    if (!cli.empty())
        return cli;
    return doc_token(doc);
}

RestartHint restart_hint(const std::optional<ListenSpec>& cli_listen, const std::string& cli_token,
    const nlohmann::json& before, const nlohmann::json& after)
{
    // 有效值变化 → 需重启。CLI 覆盖时新旧有效值相同，该部分天然为 false（Q15）
    RestartHint hint;
    hint.restart_required = resolve_listen(cli_listen, before) != resolve_listen(cli_listen, after)
        || resolve_token(cli_token, before) != resolve_token(cli_token, after);

    // CLI 覆盖 + 文档字段被改 → 提示"改了也不生效"
    std::string warning;
    if (cli_listen && doc_listen(before) != doc_listen(after)) {
        warning = "listen 由 --listen 参数覆盖，配置文件中的修改不生效";
    }
    if (!cli_token.empty() && doc_token(before) != doc_token(after)) {
        if (!warning.empty())
            warning += "；";
        warning += "token 由 --token 参数覆盖，配置文件中的修改不生效";
    }
    hint.warning = std::move(warning);
    return hint;
}

ReadonlyConfig read_config_readonly(const std::filesystem::path& file_path)
{
    ReadonlyConfig result;
    std::error_code ec;
    if (!std::filesystem::exists(file_path, ec)) {
        if (ec) {
            result.error = "无法检查配置文件（" + file_path.string() + "）: " + ec.message();
            return result;
        }
        result.ok = true;
        result.exists = false;
        return result;
    }

    std::string error;
    auto parsed = read_json_object_file(file_path, error);
    if (parsed) {
        const VersionCheck version_check = check_version(*parsed);
        if (!version_check.ok) {
            result.error = version_check.detail + "（" + file_path.string() + "）";
            return result;
        }
        result.ok = true;
        result.exists = true;
        result.doc = std::move(*parsed);
        return result;
    }

    // 主文件损坏 → 与启动同款：采纳有效 .bak（只读，不回写）
    std::filesystem::path bak = file_path;
    bak += ".bak";
    if (!std::filesystem::exists(bak, ec)) {
        result.error = "配置文件损坏: " + error + "，且不存在备份（" + bak.string() + "）";
        return result;
    }
    std::string bak_error;
    auto bak_doc = read_json_object_file(bak, bak_error);
    if (!bak_doc) {
        result.error = "配置文件损坏: " + error + "；备份不可用: " + bak_error;
        return result;
    }
    const VersionCheck bak_version = check_version(*bak_doc);
    if (!bak_version.ok) {
        result.error = "配置文件损坏: " + error + "；备份不可用: " + bak_version.detail;
        return result;
    }
    result.ok = true;
    result.exists = true;
    result.doc = std::move(*bak_doc);
    return result;
}

// ---- ConfigStore 本体 ----

struct ConfigStore::Impl {
    explicit Impl(std::filesystem::path p)
        : file(std::move(p))
    {
    }

    std::filesystem::path file;
    nlohmann::json doc;
    mutable std::mutex mutex;

    std::filesystem::path bak_path() const
    {
        std::filesystem::path bak = file;
        bak += ".bak";
        return bak;
    }

    // 读 + 解析（不含版本校验）：损坏（打不开/非 JSON/非 object）→ nullopt + error
    std::optional<nlohmann::json> read_document(
        const std::filesystem::path& path, std::string& error);
    // 落盘：make_bak = 先滚动 .bak（Q6）；tmp + rename 原子替换；POSIX 0600
    bool write_file(const nlohmann::json& content, bool make_bak, std::string& error);
};

std::optional<nlohmann::json> ConfigStore::Impl::read_document(
    const std::filesystem::path& path, std::string& error)
{
    return read_json_object_file(path, error);
}

bool ConfigStore::Impl::write_file(
    const nlohmann::json& content, bool make_bak, std::string& error)
{
    std::error_code ec;

    // 父目录（首建时 config/ 可能不存在）
    const auto parent = file.parent_path();
    if (!parent.empty()) {
        std::filesystem::create_directories(parent, ec);
        if (ec) {
            error = "目录创建失败: " + ec.message();
            return false;
        }
    }

    // Q6：主文件存在才滚动 .bak（首建/恢复回写路径不碰备份——恢复源即 .bak 本身）
    if (make_bak && std::filesystem::exists(file, ec)) {
        std::filesystem::copy_file(file, bak_path(),
            std::filesystem::copy_options::overwrite_existing, ec);
        if (ec) {
            error = "备份写入失败: " + ec.message();
            return false;
        }
    }

    // tmp + rename 原子替换：中断至多留下一个 .tmp 残骸，主文件不半写
    std::filesystem::path tmp = file;
    tmp += ".tmp";
    {
        std::ofstream out { tmp, std::ios::binary | std::ios::trunc };
        if (!out) {
            error = "临时文件打开失败（" + tmp.string() + "）";
            return false;
        }
        out << content.dump(2) << '\n';
        out.flush();
        if (!out) {
            out.close();
            std::filesystem::remove(tmp, ec);
            error = "临时文件写入失败（" + tmp.string() + "）";
            return false;
        }
    }

    // 秘密文件（含 token）收紧权限；失败不阻断（平台差异容忍，仅日志级别问题）
#if !defined(_WIN32)
    std::filesystem::permissions(tmp,
        std::filesystem::perms::owner_read | std::filesystem::perms::owner_write,
        std::filesystem::perm_options::replace, ec);
    if (ec) {
        spdlog::warn("配置文件权限收紧失败（{}）: {}，token 文件可能对同机其他用户可读",
            tmp.string(), ec.message());
    }
    ec.clear();
#endif

    std::filesystem::rename(tmp, file, ec);
    if (ec) {
        std::filesystem::remove(tmp, ec);
        error = "原子替换失败: " + ec.message();
        return false;
    }
    spdlog::debug("配置文件已原子写盘: {}（备份滚动={}）", file.string(), make_bak);
    return true;
}

ConfigStore::ConfigStore(std::filesystem::path file_path)
    : impl_(std::make_unique<Impl>(std::move(file_path)))
{
}

ConfigStore::~ConfigStore() = default;

InitResult ConfigStore::load_and_init()
{
    InitResult result;
    std::lock_guard<std::mutex> lock(impl_->mutex);
    std::error_code ec;

    if (!std::filesystem::exists(impl_->file, ec)) {
        // Q14a：首建完整骨架；Q3：token 无条件生成（与监听地址无关，
        // 保证"先回环跑、后切 0.0.0.0"零二次干预）
        impl_->doc = make_skeleton(generate_token());
        std::string error;
        if (impl_->write_file(impl_->doc, /*make_bak=*/false, error)) {
            spdlog::info("配置文件不存在，已创建默认配置: {}", impl_->file.string());
        } else {
            // Q13a：启动写盘失败不拒启——token 留内存继续跑，重启后重新生成
            spdlog::error("默认配置写盘失败（{}）：token 仅存于内存，重启后将重新生成", error);
        }
        result.ok = true;
        return result;
    }

    std::string error;
    auto parsed = impl_->read_document(impl_->file, error);
    // disk_doc_ok：主文件在盘上处于可信状态（.bak 滚动只在此时进行，Q6）
    bool disk_doc_ok = false;
    if (parsed) {
        // version 不识别 → 拒启；不尝试 .bak——静默丢弃用户的新版本配置比拒绝更危险
        const VersionCheck version_check = check_version(*parsed);
        if (!version_check.ok) {
            result.error = version_check.detail + "（" + impl_->file.string() + "）";
            return result;
        }
        if (auto listen_error = check_startup_listen(*parsed)) {
            result.error = *listen_error + "（" + impl_->file.string() + "）";
            return result;
        }
        impl_->doc = std::move(*parsed);
        disk_doc_ok = true;
        spdlog::debug("已读取现有配置: {}", impl_->file.string());
    } else {
        // Q5a：主文件损坏 → .bak 采纳回写；.bak 缺失/同坏 → 拒启
        const auto bak = impl_->bak_path();
        if (!std::filesystem::exists(bak, ec)) {
            result.error = "配置文件损坏: " + error + "，且不存在备份（" + bak.string() + "）";
            return result;
        }
        std::string bak_error;
        auto bak_doc = impl_->read_document(bak, bak_error);
        VersionCheck bak_version;
        std::optional<std::string> bak_listen_error;
        if (bak_doc) {
            bak_version = check_version(*bak_doc);
            if (bak_version.ok) {
                bak_listen_error = check_startup_listen(*bak_doc);
            }
        }
        if (!bak_doc || !bak_version.ok || bak_listen_error) {
            result.error = "配置文件损坏: " + error + "；备份不可用: "
                + (bak_doc ? (bak_listen_error ? *bak_listen_error : bak_version.detail)
                           : bak_error);
            return result;
        }
        impl_->doc = std::move(*bak_doc);
        spdlog::warn("主配置文件损坏（{}），已从备份采纳: {}", error, bak.string());
        std::string write_error;
        if (impl_->write_file(impl_->doc, /*make_bak=*/false, write_error)) {
            disk_doc_ok = true; // 主文件已回写为采纳内容
        } else {
            spdlog::error("恢复内容回写主配置失败: {}", write_error);
        }
    }

    // listen 缺失/null → 先补默认 host/port 骨架（避免写出只有 token 的残缺 listen）
    if (!impl_->doc.contains("listen") || impl_->doc["listen"].is_null()) {
        impl_->doc["listen"] = nlohmann::json {
            { "host", kDefaultListen.host },
            { "port", kDefaultListen.port },
        };
    }

    // Q3：token 缺失/为空 → 无条件生成补写。
    // .bak 仅在主文件可信时滚动——避免用未知状态的主文件覆盖好备份
    if (doc_token(impl_->doc).empty()) {
        impl_->doc["listen"]["token"] = generate_token();
        std::string write_error;
        if (impl_->write_file(impl_->doc, disk_doc_ok, write_error)) {
            spdlog::info("已生成访问 token 并写入配置文件");
        } else {
            spdlog::error("token 写盘失败（{}）：token 仅存于内存，重启后将重新生成", write_error);
        }
    }

    result.ok = true;
    return result;
}

nlohmann::json ConfigStore::document() const
{
    std::lock_guard<std::mutex> lock(impl_->mutex);
    return impl_->doc;
}

ApplyResult ConfigStore::apply(const nlohmann::json& body)
{
    std::lock_guard<std::mutex> lock(impl_->mutex);
    ApplyResult result;

    // ---- 校验（与 HTTP 共用的纯校验，先于任何副作用）----
    if (ApplyResult validation = validate_config(body); !validation.ok) {
        return validation;
    }

    // ---- 落盘：.bak 滚动（Q6）→ tmp+rename 原子写；失败则内存不变（Q13b）----
    std::string write_error;
    if (!impl_->write_file(body, /*make_bak=*/true, write_error)) {
        return make_apply_error(500, "config_write_failed", nlohmann::json::object(),
            "配置写盘失败: " + write_error);
    }

    impl_->doc = body; // 成功才更新内存：GET 与磁盘严格一致
    result.ok = true;
    result.status = 200;
    return result;
}

ApplyResult ConfigStore::apply_task_queue(const nlohmann::json& queue)
{
    std::lock_guard<std::mutex> lock(impl_->mutex);
    ApplyResult result;

    if (!queue.is_array()) {
        return make_apply_error(400, "invalid_task_queue", nlohmann::json::object(),
            "task_queue 必须为 JSON 数组");
    }

    nlohmann::json next = impl_->doc.is_object() ? impl_->doc : nlohmann::json::object();
    next["task_queue"] = queue;

    std::string write_error;
    if (!impl_->write_file(next, /*make_bak=*/true, write_error)) {
        return make_apply_error(500, "config_write_failed", nlohmann::json::object(),
            "配置写盘失败: " + write_error);
    }

    impl_->doc = std::move(next);
    result.ok = true;
    result.status = 200;
    return result;
}

} // namespace maaweb::webui::config
