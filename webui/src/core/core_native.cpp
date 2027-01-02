#include "core/core_native.h"

#include "core/asst/AsstCaller.h"
#include "core/asst/AsstPort.h"
#include "core/load_diagnostics.h"
#include "core/task_contract.h"
#include "util/path_encoding.h"

#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <vector>

#if defined(_WIN32)
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace maaweb::webui::core {

namespace {

    // ---- 平台动态库装载（Windows / POSIX 双态，规则 2：运行时加载）----

    // 句柄类型。装载成功后永不关闭（见 CoreNative 类注释）
#if defined(_WIN32)
    using LibHandle = HMODULE;

    std::string windows_error_message(DWORD code)
    {
        wchar_t* buffer = nullptr;
        const DWORD length = ::FormatMessageW(
            FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
            nullptr, code, 0, reinterpret_cast<LPWSTR>(&buffer), 0, nullptr);
        if (length == 0) {
            return { }; // 仍由 windows_load_error 给出错误码和建议
        }
        const std::unique_ptr<wchar_t, decltype(&::LocalFree)> message(buffer, ::LocalFree);
        const int chars = static_cast<int>(length);
        const int size = ::WideCharToMultiByte(CP_UTF8, 0, message.get(), chars, nullptr, 0, nullptr, nullptr);
        if (size == 0) {
            return { };
        }
        std::string utf8(size, '\0');
        if (::WideCharToMultiByte(CP_UTF8, 0, message.get(), chars, utf8.data(), size, nullptr, nullptr) == 0) {
            return { };
        }
        return utf8;
    }
#else
    using LibHandle = void*;
#endif

    // 返回空串 = 成功；非空 = 人读错误（附平台错误码，进 CoreLoadResult.detail）
    std::string open_library(LibHandle& handle, const std::filesystem::path& path)
    {
#if defined(_WIN32)
        handle = ::LoadLibraryW(path.c_str());
        if (handle == nullptr) {
            const DWORD code = ::GetLastError();
            return windows_load_error(code, windows_error_message(code));
        }
        return { };
#else
        // RTLD_NOW：装载期即解析全部重定位，问题早暴露；RTLD_LOCAL：core 符号
        // 不污染进程全局名字空间（对 daemon 内其他 dlopen 无影响）。
        // RTLD_DEEPBIND：entry 启动时已加载 desktop → GTK/WebKit → 系统 libjpeg，
        // 而 MaaCore 自带的 OpenCV 内嵌了另一份 libjpeg（JPEG_LIB_VERSION 不同）；
        // 不加 DEEPBIND 时 OpenCV 的 jpeg_* 符号会被系统库插入，进入战斗保存
        // debug/map 调试图时 jpeg_CreateCompress 版本校验失败并崩溃。
        handle = ::dlopen(
            path.c_str(),
            RTLD_NOW | RTLD_LOCAL
#if defined(RTLD_DEEPBIND)
                | RTLD_DEEPBIND
#endif
        );
        if (handle == nullptr) {
            const char* error = ::dlerror();
            return posix_load_error(error != nullptr ? error : "");
        }
        return { };
#endif
    }

    void* resolve_symbol(LibHandle handle, const char* name)
    {
#if defined(_WIN32)
        return reinterpret_cast<void*>(::GetProcAddress(handle, name));
#else
        return ::dlsym(handle, name);
#endif
    }

    // ---- 函数指针签名：decltype(&AsstXxx) 直取 vendored 头的声明 ----
    // unevaluated 语境不构成 odr-use（构建期不链接 core，D9）；
    // vendored 头与实际 core 的签名漂移在编译期即暴露。

    using FnSetUserDir = decltype(&AsstSetUserDir);
    using FnLoadResource = decltype(&AsstLoadResource);
    using FnCreateEx = decltype(&AsstCreateEx);
    using FnDestroy = decltype(&AsstDestroy);
    using FnSetInstanceOption = decltype(&AsstSetInstanceOption);
    using FnSetConnectionExtras = decltype(&AsstSetConnectionExtras);
    using FnAsyncConnect = decltype(&AsstAsyncConnect);
    using FnAsyncScreencap = decltype(&AsstAsyncScreencap);
    using FnAppendTask = decltype(&AsstAppendTask);
    using FnSetTaskParams = decltype(&AsstSetTaskParams);
    using FnStart = decltype(&AsstStart);
    using FnStop = decltype(&AsstStop);
    using FnRunning = decltype(&AsstRunning);
    using FnConnected = decltype(&AsstConnected);
    using FnGetImage = decltype(&AsstGetImage);
    using FnGetNullSize = decltype(&AsstGetNullSize);
    using FnGetVersion = decltype(&AsstGetVersion);

    // AsstGetImage 的截图缓冲上界：PNG 字节流无"先探 size"协议
    // （null buff 即返回 NullSize），取 2K 级分辨率 PNG 的充分余量。
    // MaaWpfGui 同款做法（1280*720*3 起租，此处放宽到 16MB 覆盖 2560x1440）
    constexpr AsstSize kScreencapBufferBytes = AsstSize { 16 } * 1024 * 1024;

} // namespace

struct CoreNative::Impl {

    // 解析后的 core API 表（load 成功后全量非空）
    struct Api {
        FnSetUserDir set_user_dir = nullptr;
        FnLoadResource load_resource = nullptr;
        FnCreateEx create_ex = nullptr;
        FnDestroy destroy = nullptr;
        FnSetInstanceOption set_instance_option = nullptr;
        FnSetConnectionExtras set_connection_extras = nullptr;
        FnAsyncConnect async_connect = nullptr;
        FnAsyncScreencap async_screencap = nullptr;
        FnAppendTask append_task = nullptr;
        FnSetTaskParams set_task_params = nullptr;
        FnStart start = nullptr;
        FnStop stop = nullptr;
        FnRunning running = nullptr;
        FnConnected connected = nullptr;
        FnGetImage get_image = nullptr;
        FnGetNullSize get_null_size = nullptr;
        FnGetVersion get_version = nullptr;
    };

    explicit Impl(CoreCallbacks cbs)
        : callbacks(std::move(cbs))
    {
    }

    // 构造期冻结：回调线程无锁访问（trampoline 只读此对象）
    CoreCallbacks callbacks;

    // 句柄生命周期锁：screencap 持共享锁跨慢截图调用；load/disconnect/析构持独占锁
    // 销毁或重建句柄。锁序固定 handle_mutex → mutex（禁止持 mutex 后再取 handle_mutex），
    // 使 status/stop 等只取 mutex 的接口不被慢截图阻塞。
    mutable std::shared_mutex handle_mutex;
    mutable std::mutex mutex; // 只保护 handle / loaded / version

    // ---- 锁内状态 ----
    LibHandle lib = nullptr; // 由进程持有至退出，仅记录供诊断
    Api api { };
    AsstHandle handle = nullptr;
    bool loaded = false;
    std::string version_;

    // ---- 回调投递（core 内部线程；对应 daemon 侧 publish_raw）----
    // custom_arg = &this->callbacks（Impl 堆分配地址稳定；
    // core 实例销毁先于本对象析构——~CoreNative 保证时序）
    static void ASST_CALL trampoline(AsstMsgId msg, const char* details_json, void* custom_arg)
    {
        const auto* callbacks = static_cast<const CoreCallbacks*>(custom_arg);
        // details_json 由 core 保证非空（AsstApiCallback 契约）；防御性判空
        if (callbacks->on_message && details_json != nullptr) {
            // string_view 零拷贝透传：拷贝归 bus 生产者侧（规则 3 划界）
            callbacks->on_message(msg, details_json);
        }
    }
};

// ---- 生命周期 ----

CoreNative::CoreNative(CoreCallbacks callbacks)
    : impl_(std::make_unique<Impl>(std::move(callbacks)))
{
}

CoreNative::~CoreNative()
{
    std::unique_lock handle_lock(impl_->handle_mutex);
    std::lock_guard lock(impl_->mutex);
    // 卸载序列：先停再销毁实例；lib 句柄不关闭（类注释）
    if (impl_->handle != nullptr) {
        if (impl_->api.running(impl_->handle)) {
            impl_->api.stop(impl_->handle);
        }
        impl_->api.destroy(impl_->handle);
        impl_->handle = nullptr;
    }
}

// ---- MaaCoreAdapter ----

CoreLoadResult CoreNative::load(const CorePaths& paths)
{
    std::unique_lock handle_lock(impl_->handle_mutex);
    std::lock_guard lock(impl_->mutex);
    if (impl_->loaded) {
        return CoreLoadResult::success(); // 幂等：重复 load 直接成功（对齐 Stub）
    }

    const auto load_started = std::chrono::steady_clock::now();
    const std::string lib_utf8 = util::path_to_utf8(paths.lib_path);
    const std::string resource_root_utf8 = util::path_to_utf8(paths.resource_root);
    const std::string user_dir_utf8 = util::path_to_utf8(paths.user_dir);
    spdlog::debug("CoreNative 装载开始: lib={} resource_root={} user_dir={}",
        lib_utf8, resource_root_utf8, user_dir_utf8);

    // ① 动态库存在性（probe 已保证，此处兜底——CorePaths 亦可不经 probe 组装）
    std::error_code ec;
    if (paths.lib_path.empty() || !std::filesystem::is_regular_file(paths.lib_path, ec)) {
        return { false, "lib_missing",
            "MaaCore 动态库不存在: "
                + (paths.lib_path.empty() ? std::string("(未指定)") : lib_utf8)
                + "。修复：将 MAA 官方包的动态库与 resource/ 放入可执行文件同目录，"
                  "或以 --core-dir / MAA_CORE_DIR 指定其所在目录" };
    }

    // ② 运行时装载（依赖解析失败在此暴露）
    if (auto error = open_library(impl_->lib, paths.lib_path); !error.empty()) {
        return { false, "dlopen_failed", lib_utf8 + ": " + error };
    }

    // ③ 符号解析：必需符号全量、缺失即失败（缺谁报谁）
    {
        struct Entry {
            const char* name;
            void** slot;
        };
        const Entry entries[] = {
            { "AsstSetUserDir", reinterpret_cast<void**>(&impl_->api.set_user_dir) },
            { "AsstLoadResource", reinterpret_cast<void**>(&impl_->api.load_resource) },
            { "AsstCreateEx", reinterpret_cast<void**>(&impl_->api.create_ex) },
            { "AsstDestroy", reinterpret_cast<void**>(&impl_->api.destroy) },
            { "AsstSetInstanceOption", reinterpret_cast<void**>(&impl_->api.set_instance_option) },
            { "AsstSetConnectionExtras", reinterpret_cast<void**>(&impl_->api.set_connection_extras) },
            { "AsstAsyncConnect", reinterpret_cast<void**>(&impl_->api.async_connect) },
            { "AsstAsyncScreencap", reinterpret_cast<void**>(&impl_->api.async_screencap) },
            { "AsstAppendTask", reinterpret_cast<void**>(&impl_->api.append_task) },
            { "AsstSetTaskParams", reinterpret_cast<void**>(&impl_->api.set_task_params) },
            { "AsstStart", reinterpret_cast<void**>(&impl_->api.start) },
            { "AsstStop", reinterpret_cast<void**>(&impl_->api.stop) },
            { "AsstRunning", reinterpret_cast<void**>(&impl_->api.running) },
            { "AsstConnected", reinterpret_cast<void**>(&impl_->api.connected) },
            { "AsstGetImage", reinterpret_cast<void**>(&impl_->api.get_image) },
            { "AsstGetNullSize", reinterpret_cast<void**>(&impl_->api.get_null_size) },
            { "AsstGetVersion", reinterpret_cast<void**>(&impl_->api.get_version) },
        };
        std::string missing;
        for (const Entry& entry : entries) {
            if (*entry.slot == nullptr) {
                // *slot 类型为 void*（&api.xxx 经 reinterpret_cast 别名），
                // 函数指针与 void* 的往返转换沿用 dlsym/GetProcAddress 通行约定
                *entry.slot = resolve_symbol(impl_->lib, entry.name);
            }
            if (*entry.slot == nullptr) {
                if (!missing.empty()) {
                    missing += ", ";
                }
                missing += entry.name;
            }
        }
        if (!missing.empty()) {
            return { false, "symbol_missing",
                lib_utf8 + " 缺失导出符号: " + missing
                    + "。动态库版本与 MaaWeb 适配的 AsstCaller.h 不匹配，"
                      "请使用与之配套的 MAA 版本" };
        }
    }

    // ④ 用户数据目录（AsstSetUserDir；core 侧在其下建 debug/ cache/）
    // MaaCore C API 路径参数契约是 UTF-8（core 内部转 UTF-16），不能传 CP_ACP 窄串。
    if (paths.user_dir.empty() || !impl_->api.set_user_dir(user_dir_utf8.c_str())) {
        return { false, "set_user_dir_failed",
            "AsstSetUserDir 失败: "
                + (paths.user_dir.empty() ? std::string("(未指定)") : user_dir_utf8)
                + "。检查路径存在性与写权限" };
    }

    // ⑤ 资源装载（注意：传 resource/ 的上级目录，AsstLoadResource 语义）
    if (!impl_->api.load_resource(resource_root_utf8.c_str())) {
        return { false, "resource_load_failed",
            "AsstLoadResource 失败: " + resource_root_utf8
                + "（应传 resource/ 的上级目录）。检查目录结构与版本配套；"
                  "core 侧诊断见用户目录下 debug/asst.log" };
    }

    // ⑥ 创建实例并注入回调
    impl_->handle = impl_->api.create_ex(&Impl::trampoline, &impl_->callbacks);
    if (impl_->handle == nullptr) {
        return { false, "create_failed",
            "AsstCreateEx 返回空实例。资源装载状态异常或 core 初始化失败，"
            "详见用户目录下 debug/asst.log" };
    }

    // ⑦ 版本探测缓存（AsstGetVersion 为 core 静态数据，load 期一次取回）
    const char* version = impl_->api.get_version();
    impl_->version_ = version != nullptr ? version : "";

    impl_->loaded = true;
    const auto elapsed = std::chrono::steady_clock::now() - load_started;
    spdlog::debug("CoreNative 装载完成: version={}（总耗时 {}ms）", impl_->version_,
        std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count());
    return CoreLoadResult::success();
}

std::string CoreNative::version() const
{
    std::lock_guard lock(impl_->mutex);
    return impl_->version_; // 未装载 = 空串（对齐契约：装载后才有版本）
}

bool CoreNative::connected() const
{
    std::lock_guard lock(impl_->mutex);
    return impl_->loaded && impl_->handle != nullptr && impl_->api.connected(impl_->handle);
}

bool CoreNative::running() const
{
    std::lock_guard lock(impl_->mutex);
    return impl_->loaded && impl_->handle != nullptr && impl_->api.running(impl_->handle);
}

AsyncCallId CoreNative::async_connect(const ConnectParams& params)
{
    std::lock_guard lock(impl_->mutex);
    if (!impl_->loaded || impl_->handle == nullptr) {
        spdlog::warn("CoreNative 未装载，拒绝提交连接请求");
        return kInvalidAsyncCallId; // 对齐契约：未装载提交失败
    }
    // block=0（异步）；结果经回调流 AsyncCallInfo{what:"Connect"} 回传
    const AsyncCallId call_id = impl_->api.async_connect(impl_->handle, params.adb_path.c_str(),
        params.address.c_str(), params.config.c_str(), /*block=*/0);
    spdlog::debug("CoreNative AsstAsyncConnect: address={} adb_path={} config={} -> call_id={}",
        params.address, params.adb_path, params.config, call_id);
    return call_id;
}

bool CoreNative::disconnect()
{
    // 独占句柄锁：等待在途 screencap 完成后再销毁重建，杜绝销毁后被慢截图继续使用
    std::unique_lock handle_lock(impl_->handle_mutex);
    std::lock_guard lock(impl_->mutex);
    if (!impl_->loaded || impl_->handle == nullptr) {
        return false;
    }
    if (impl_->api.running(impl_->handle) || !impl_->api.connected(impl_->handle)) {
        return false;
    }
    // C API 无断开接口：AsstDestroy 销毁实例（析构停线程并释放控制器）后以同一回调
    // 重建新实例；已装载资源为进程级单例，保留可用。
    impl_->api.destroy(impl_->handle);
    impl_->handle = impl_->api.create_ex(&Impl::trampoline, &impl_->callbacks);
    if (impl_->handle == nullptr) {
        spdlog::error("断开连接后重建 core 实例失败（后续连接不可用，需重启 daemon）");
        return false;
    }
    spdlog::info("已断开设备连接（重建 core 实例，资源保持已装载）");
    return true;
}

bool CoreNative::set_instance_option(InstanceOptionKey key, std::string_view value)
{
    std::lock_guard lock(impl_->mutex);
    if (!impl_->loaded || impl_->handle == nullptr) {
        return false;
    }
    const std::string value_str { value }; // c_str 生命周期
    // 值域校验归 core（真值域判断比 Stub 副本更可靠——防漂移的正向价值）
    const bool ok = impl_->api.set_instance_option(
        impl_->handle, static_cast<AsstInstanceOptionKey>(key), value_str.c_str());
    if (!ok) {
        spdlog::debug("CoreNative AsstSetInstanceOption 被拒绝: key={} value={}",
            static_cast<int>(key), value_str);
    }
    return ok;
}

bool CoreNative::set_connection_extras(std::string_view name, const nlohmann::json& extras)
{
    std::lock_guard lock(impl_->mutex);
    // AsstSetConnectionExtras 返回 void，调用前在适配器层校验名称和对象类型。
    if (!impl_->loaded || name.empty() || !extras.is_object()) {
        spdlog::debug("CoreNative set_connection_extras 参数无效: loaded={} name={} is_object={}",
            impl_->loaded, std::string(name), extras.is_object());
        return false;
    }
    const std::string name_str { name };
    const std::string extras_str = extras.dump();
    impl_->api.set_connection_extras(name_str.c_str(), extras_str.c_str());
    spdlog::debug("CoreNative set_connection_extras 已下发: name={}", name_str);
    return true;
}

TaskId CoreNative::append_task(std::string_view type, const nlohmann::json& params)
{
    const auto* object = normalize_params_object(params);
    std::lock_guard lock(impl_->mutex);
    if (!impl_->loaded || impl_->handle == nullptr || !object) {
        return kInvalidTaskId;
    }
    const std::string type_str { type };
    const TaskId task_id
        = impl_->api.append_task(impl_->handle, type_str.c_str(), object->dump().c_str());
    if (task_id <= kInvalidTaskId) {
        spdlog::warn("CoreNative AsstAppendTask 被拒绝: type={}", type_str);
    } else {
        spdlog::debug("CoreNative AsstAppendTask: type={} -> task_id={}", type_str, task_id);
    }
    return task_id;
}

bool CoreNative::set_task_params(TaskId id, const nlohmann::json& params)
{
    const auto* object = normalize_params_object(params);
    std::lock_guard lock(impl_->mutex);
    if (!impl_->loaded || impl_->handle == nullptr || !object) {
        return false;
    }
    const bool ok = impl_->api.set_task_params(impl_->handle, id, object->dump().c_str());
    if (!ok) {
        spdlog::debug("CoreNative AsstSetTaskParams 被拒绝: task_id={}", id);
    }
    return ok;
}

bool CoreNative::start()
{
    std::lock_guard lock(impl_->mutex);
    if (!impl_->loaded || impl_->handle == nullptr) {
        return false;
    }
    // Assistant::start 只检查工作线程是否空闲，连接和队列由 daemon 预检。
    const bool ok = impl_->api.start(impl_->handle);
    if (!ok) {
        spdlog::warn("CoreNative AsstStart 返回失败");
    } else {
        spdlog::debug("CoreNative AsstStart 已受理");
    }
    return ok;
}

bool CoreNative::stop()
{
    std::lock_guard lock(impl_->mutex);
    if (!impl_->loaded || impl_->handle == nullptr) {
        return false;
    }
    // 对齐 Stub 契约：非运行中 stop 无效果（core 侧 AsstStop 恒 true，
    // 语义收敛在适配器层，停机路径 daemon 无条件调 stop 不受影响）
    if (!impl_->api.running(impl_->handle)) {
        spdlog::debug("CoreNative AsstStop 跳过：当前未运行");
        return false;
    }
    const bool ok = impl_->api.stop(impl_->handle);
    spdlog::debug("CoreNative AsstStop -> {}", ok);
    return ok;
}

bool CoreNative::clear_tasks()
{
    std::lock_guard lock(impl_->mutex);
    if (!impl_->loaded || impl_->handle == nullptr) {
        return false;
    }
    // Assistant::stop 在空闲时也会清空待跑队列，且不发任务链事件。
    if (impl_->api.running(impl_->handle)) {
        spdlog::debug("CoreNative clear_tasks 拒绝：任务运行中，不允许清空队列");
        return false;
    }
    const bool ok = impl_->api.stop(impl_->handle);
    spdlog::debug("CoreNative clear_tasks -> {}", ok);
    return ok;
}

std::optional<std::vector<std::uint8_t>> CoreNative::screencap(bool force_refresh)
{
    // 共享句柄锁跨整个慢截图（async_screencap 可能阻塞数百毫秒到数秒）：阻止 disconnect
    // 中途销毁句柄；同时不持 impl_->mutex，不阻塞 status/stop/connected 等查询。
    std::shared_lock handle_lock(impl_->handle_mutex);
    AsstHandle handle = nullptr;
    Impl::Api api;
    {
        std::lock_guard lock(impl_->mutex);
        if (!impl_->loaded || impl_->handle == nullptr) {
            spdlog::debug("CoreNative screencap 跳过：core 未装载");
            return std::nullopt;
        }
        handle = impl_->handle;
        api = impl_->api;
    }

    if (!api.connected(handle)) {
        spdlog::debug("CoreNative screencap 跳过：设备未连接");
        return std::nullopt;
    }
    if (force_refresh) {
        // block=1：等待 core 异步调用线程完成本次截图（成功与否经 AsyncCallInfo 回调）。
        // 与 MaaWpfGui 连接测试同款顺序：先强制刷新，再取 PNG。
        const AsyncCallId call_id = api.async_screencap(handle, /*block=*/1);
        if (call_id <= kInvalidAsyncCallId) {
            spdlog::warn("CoreNative AsstAsyncScreencap 提交失败");
            return std::nullopt;
        }
        spdlog::debug("CoreNative AsstAsyncScreencap 已提交: call_id={}", call_id);
    }

    // 协议：预租大缓冲单次取 PNG；NullSize = 无图（未连接/无缓存帧）
    std::vector<std::uint8_t> buffer(kScreencapBufferBytes);
    const AsstSize size = api.get_image(handle, buffer.data(), buffer.size());
    if (size == api.get_null_size() || size == 0 || size > buffer.size()) {
        spdlog::warn("CoreNative AsstGetImage 未返回有效图像: size={} null_size={} buffer={}",
            size, api.get_null_size(), buffer.size());
        return std::nullopt;
    }
    buffer.resize(static_cast<std::size_t>(size));
    spdlog::debug("CoreNative 截图成功: {} 字节", buffer.size());
    return buffer;
}

} // namespace maaweb::webui::core
