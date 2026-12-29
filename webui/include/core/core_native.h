#pragma once

#include "core/maa_core_adapter.h"

#include <memory>
#include <string_view>

namespace maaweb::webui::core {

// CoreLoadResult.code 值域（002 条目③：结构化报错）。daemon 据此分派
// 拒启/降级（M2 裁决 D-a），契约测试据此断言失败路径
inline constexpr std::string_view kLoadCodeLibMissing = "lib_missing";
inline constexpr std::string_view kLoadCodeDlopenFailed = "dlopen_failed";
inline constexpr std::string_view kLoadCodeSymbolMissing = "symbol_missing";
inline constexpr std::string_view kLoadCodeSetUserDirFailed = "set_user_dir_failed";
inline constexpr std::string_view kLoadCodeResourceLoadFailed = "resource_load_failed";
inline constexpr std::string_view kLoadCodeCreateFailed = "create_failed";

// MaaCoreAdapter 的 Native 实现（002 条目③）：运行时 dlopen / LoadLibrary
// 加载 MaaCore 动态库 + 函数指针表直转，构建期零链接（D9）。
//
// 装载序列（每步失败即返回结构化结果，不留半初始化）：
//   lib 存在 → dlopen → 符号解析 → AsstSetUserDir → AsstLoadResource
//   （resource_root = resource/ 上级目录）→ AsstCreateEx（回关注入一次完成）
//   → AsstGetVersion 缓存
//
// 线程模型：Asst* 调用可从任意线程进入。mutex 保护 handle/loaded/version_ 读写，
// handle_mutex（shared_mutex）保护句柄生命周期：screencap 持共享锁跨慢截图调用，
// load/disconnect/析构持独占锁销毁或重建句柄；锁序固定 handle_mutex → mutex。
// 回调 trampoline 在 core 内部线程触发，只访问构造期冻结的 callbacks、不加锁——
// 规则 3 的"回调零阻塞"由调用方保证 on_message 轻量（daemon 侧 = bus publish_raw，
// 拷贝 + 无锁入队）。
//
// 卸载策略（M2 裁决 D-b）：析构只 AsstStop + AsstDestroy，不 dlclose——
// MaaCore 全局静态状态多、teardown 顺序不可控，GUI 先例（MaaWpfGui /
// MAAUnified）均为加载后永不卸载；句柄泄漏量恒定（daemon 生命周期 =
// 进程生命周期）。装载失败的半程句柄同理泄漏，进程内不重试 load。
class CoreNative : public MaaCoreAdapter {
public:
    // callbacks.on_message 在 core 回调线程触发
    explicit CoreNative(CoreCallbacks callbacks);
    ~CoreNative() override;

    CoreNative(const CoreNative&) = delete;
    CoreNative& operator=(const CoreNative&) = delete;

    CoreLoadResult load(const CorePaths& paths) override;
    std::string version() const override;
    bool connected() const override;
    bool running() const override;
    AsyncCallId async_connect(const ConnectParams& params) override;
    bool disconnect() override;
    bool set_instance_option(InstanceOptionKey key, std::string_view value) override;
    bool set_connection_extras(std::string_view name, const nlohmann::json& extras) override;
    TaskId append_task(std::string_view type, const nlohmann::json& params) override;
    bool set_task_params(TaskId id, const nlohmann::json& params) override;
    bool start() override;
    bool stop() override;
    bool clear_tasks() override;
    std::optional<std::vector<std::uint8_t>> screencap(bool force_refresh = true) override;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace maaweb::webui::core
