#include "tasks/connect_request.h"

#include "config/config_store.h"
#include "util/path_encoding.h"

#include <spdlog/spdlog.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <cstdlib>
#include <unistd.h>
#endif

#include <utility>

namespace maaweb::webui::tasks {

namespace {
#ifdef _WIN32
    // GetBinaryTypeW 对任意扩展名为 .exe 的文本文件也会返回成功，改为校验 PE 头。
    bool is_pe_executable(const std::filesystem::path& file)
    {
        const HANDLE handle = ::CreateFileW(file.c_str(), GENERIC_READ,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
            FILE_ATTRIBUTE_NORMAL, nullptr);
        if (handle == INVALID_HANDLE_VALUE)
            return false;
        LARGE_INTEGER size { };
        bool valid = false;
        if (::GetFileSizeEx(handle, &size) && size.QuadPart >= static_cast<LONGLONG>(sizeof(IMAGE_DOS_HEADER))) {
            IMAGE_DOS_HEADER dos { };
            DWORD read = 0;
            if (::ReadFile(handle, &dos, sizeof(dos), &read, nullptr)
                && read == static_cast<DWORD>(sizeof(dos)) && dos.e_magic == IMAGE_DOS_SIGNATURE
                && dos.e_lfanew >= 0) {
                LARGE_INTEGER offset { };
                offset.QuadPart = dos.e_lfanew;
                if (offset.QuadPart + static_cast<LONGLONG>(sizeof(DWORD)) <= size.QuadPart
                    && ::SetFilePointerEx(handle, offset, nullptr, FILE_BEGIN)) {
                    DWORD signature = 0;
                    if (::ReadFile(handle, &signature, sizeof(signature), &read, nullptr)
                        && read == static_cast<DWORD>(sizeof(signature))
                        && signature == IMAGE_NT_SIGNATURE) {
                        valid = true;
                    }
                }
            }
        }
        ::CloseHandle(handle);
        return valid;
    }
#endif

    // 仅检查文件，不启动用户指定的程序。裸命令按 daemon 的搜索路径查找。
    bool executable_adb(const std::string& value)
    {
        if (value.find('\0') != std::string::npos)
            return false;
        const auto path = util::utf8_to_path(value);
#ifdef _WIN32
        std::wstring resolved(32768, L'\0');
        const DWORD count = SearchPathW(nullptr, path.c_str(), L".exe",
            static_cast<DWORD>(resolved.size()), resolved.data(), nullptr);
        return count > 0 && count < resolved.size()
            && is_pe_executable(std::filesystem::path(resolved.c_str()));
#else
        const auto executable = [](const std::filesystem::path& file) {
            std::error_code ec;
            return std::filesystem::is_regular_file(file, ec) && ::access(file.c_str(), X_OK) == 0;
        };
        if (path.has_parent_path())
            return executable(path);
        const auto* env = std::getenv("PATH");
        if (!env)
            return false;
        std::string_view dirs(env);
        while (true) {
            const auto end = dirs.find(':');
            if (executable(std::filesystem::path(dirs.substr(0, end)) / path))
                return true;
            if (end == std::string_view::npos)
                return false;
            dirs.remove_prefix(end + 1);
        }
#endif
    }

    std::string_view extras_name(const ConnectRequest& request)
    {
        if (request.touch_mode == "MaaFw")
            return request.touch_mode;
        const auto& config = request.config;
        if (config == "MuMuEmulator12" || config == "ModAVD" || config == "LDPlayer"
            || config == "WSA" || config == "WSAOld" || config == "ARPS")
            return config;
        return request.touch_mode;
    }
} // namespace

ConnectParseError parse_connect_request(const nlohmann::json& fields,
    const nlohmann::json& config_doc, ConnectRequest& out)
{
    // 缺席或全空白保留 ConnectRequest 的默认值；显式非字符串一律拒绝。
    const auto read_string = [&](const char* key, std::string& value) {
        const auto it = fields.find(key);
        if (it == fields.end()) {
            return true;
        }
        if (!it->is_string()) {
            return false;
        }
        const auto& raw = it->get_ref<const std::string&>();
        constexpr const char* spaces = " \t\r\n\f\v";
        const auto first = raw.find_first_not_of(spaces);
        if (first != std::string::npos) {
            value.assign(raw, first, raw.find_last_not_of(spaces) - first + 1);
        }
        return true;
    };
    ConnectRequest request;
    if (!read_string("adb_path", request.adb_path) || request.adb_path.empty()
        || !read_string("address", request.address) || request.address.empty()) {
        return ConnectParseError::MissingField;
    }
    if (!read_string("touch_mode", request.touch_mode)) {
        return ConnectParseError::InvalidTouchMode;
    }
    if (!read_string("config", request.config)) {
        return ConnectParseError::InvalidConfig;
    }
    if (const auto extras = fields.find("extras"); extras != fields.end() && !extras->is_null()) {
        if (!extras->is_object()) {
            return ConnectParseError::InvalidExtras;
        }
        if (!extras->empty()) {
            request.extras = *extras;
        }
    }
    request.client_type = config::doc_client_type(config_doc);
    out = std::move(request);
    return ConnectParseError::None;
}

std::optional<ConnectRequest> saved_connect_request(const nlohmann::json& config_doc)
{
    const auto conn = config_doc.find("connection");
    ConnectRequest request;
    if (conn == config_doc.end()
        || parse_connect_request(*conn, config_doc, request) != ConnectParseError::None) {
        return std::nullopt;
    }
    return request;
}

ConnectSubmitError submit_connect_request(core::MaaCoreAdapter& core_adapter,
    const ConnectRequest& request, core::AsyncCallId& call_id)
{
    call_id = core::kInvalidAsyncCallId;
    // MaaLinuxControlUnit 直接控制宿主窗口，adb_path 仅用于回调信息，旧配置常填占位符。
    const bool linux_unit = request.touch_mode == "MaaFw" && request.extras
        && request.extras->contains("control_unit")
        && request.extras->at("control_unit") == "MaaLinuxControlUnit";
    if (!linux_unit && !executable_adb(request.adb_path))
        return ConnectSubmitError::InvalidAdbPath;
    if (!core_adapter.set_instance_option(
            core::InstanceOptionKey::TouchMode, request.touch_mode)) {
        spdlog::warn("无效触控模式: touch_mode={}", request.touch_mode);
        return ConnectSubmitError::InvalidTouchMode;
    }
    if (!core_adapter.set_instance_option(
            core::InstanceOptionKey::ClientType, request.client_type)) {
        spdlog::warn("设置 client_type 选项被 core 拒绝: client_type={}", request.client_type);
    }
    if (request.extras) {
        const auto name = extras_name(request);
        auto extras = *request.extras;
        // 兼容设置页的字段名，原始 MaaCore JSON 优先，不改写磁盘配置。
        if (name == "ModAVD" && !extras.contains("root") && extras.contains("root_path"))
            extras["root"] = extras.at("root_path");
        if (name == "MuMuEmulator12") {
            if (!extras.contains("path") && extras.contains("emulator_path"))
                extras["path"] = extras.at("emulator_path");
            if (!extras.contains("touch") && request.touch_mode == "MumuExtras")
                extras["touch"] = true;
        }
        if (!core_adapter.set_connection_extras(name, extras)) {
            spdlog::warn("连接 extras 被 core 拒绝（name={}）", name);
            return ConnectSubmitError::InvalidExtras;
        }
    }
    const core::AsyncCallId id = core_adapter.async_connect(
        core::ConnectParams { request.adb_path, request.address, request.config });
    if (id <= core::kInvalidAsyncCallId) {
        spdlog::warn("提交 core 连接失败: address={} adb_path={}", request.address,
            request.adb_path);
        return ConnectSubmitError::SubmitFailed;
    }
    call_id = id;
    return ConnectSubmitError::None;
}

} // namespace maaweb::webui::tasks
