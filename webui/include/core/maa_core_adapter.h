#pragma once

#include "core/asst_msg.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json_fwd.hpp>

namespace maaweb::webui::core {

// ---- id 类型（对齐 vendored AsstCaller.h：AsstId/AsstTaskId/AsstAsyncCallId = int32_t）----

using TaskId = AsstTaskId;
using AsyncCallId = AsstAsyncCallId;

// AsstAppendTask / AsstAsyncConnect 的失败哨兵值（core 语义：0 = 拒绝/提交失败）
inline constexpr TaskId kInvalidTaskId = 0;
inline constexpr AsyncCallId kInvalidAsyncCallId = 0;

// ---- 实例选项（001：数值不在公开 AsstCaller.h 中，core 内部 AsstTypes.h 定义，
// 此处自带常量副本——MaaWpfGui AsstProxy.cs / MaaMacGui Maa.swift 同款做法）----

enum class InstanceOptionKey : AsstInstanceOptionKey {
    TouchMode = 2, // 值域（core Assistant.cpp:176-259）: "minitouch" | "maatouch" | "adb" | "MumuExtras"(构建期 EMULATOR_EXTRAS 门控) | "ModAvdExtras" | "MaaFw" | "MacPlayTools" | "MaaFwAdb"(已弃用，core 回落 maatouch)
    ClientType = 6, // 渠道字符串；仅 Androws/WSA 连接配置依赖 [PackageName] 时需要，空串 = 未设置
};

// ---- 值装载与连接参数 ----

// 装载路径（001 core 装载约定）。resource_root = resource/ 的上级目录
// （AsstLoadResource 语义）；user_dir = 用户数据目录（AsstSetUserDir）。
struct CorePaths {
    std::filesystem::path lib_path;
    std::filesystem::path resource_root;
    std::filesystem::path user_dir;
};

// 装载结果（002 条目③：结构化报错——哪个路径、缺什么、怎么修；禁止半初始化状态）
struct CoreLoadResult {
    bool ok = false;
    std::string code; // 机器可读（"lib_missing" / "resource_missing" / …）
    std::string detail; // 人读诊断

    static CoreLoadResult success() { return { true, { }, { } }; }
};

// 连接参数：纯透传 AsstAsyncConnect 三参。client_type / touch_mode 属实例选项，
// 经 set_instance_option 在连接前设置，"先选项后连接"编排归 daemon（001 接口节）。
struct ConnectParams {
    std::string adb_path;
    std::string address;
    std::string config = "General"; // 合法取值见 core resource/config.json 的 connection[].configName
};

// Stub 模拟连接失败开关（契约测试失败路径；保留地址不与真实设备地址冲突）
inline constexpr std::string_view kStubFailAddress = "__fail__";

// ---- 回调 ----

// 回调投递通道（规则 3：回调在 core 内部线程触发，实现方只允许把
// (msg, details_json) 投递进事件总线，禁止阻塞/锁链/IO）。
struct CoreCallbacks {
    std::function<void(AsstMsgId msg, std::string_view details_json)> on_message;
};

// ---- 接口 ----

// MaaWeb 对 MaaCore 的唯一访问面（D9）。daemon 装配时选择 Native(dlopen) 或 Stub。
class MaaCoreAdapter {
public:
    virtual ~MaaCoreAdapter() = default;

    // SetUserDir + LoadResource(resource_root) + 实例建立；失败给结构化原因
    virtual CoreLoadResult load(const CorePaths& paths) = 0;

    virtual std::string_view mode() const noexcept = 0;
    // 版本信息；区分实现请用 mode()
    virtual std::string version() const = 0;

    // AsstConnected / AsstRunning（001 修订：分立查询，/api/status 两字段）
    virtual bool connected() const = 0;
    virtual bool running() const = 0;

    // AsstAsyncConnect(block=0)：返回调用 id（>0 受理），≤0 = 提交失败。
    // 结果经回调流 AsyncCallInfo{what:"Connect", async_call_id, details.ret} 回传
    // （001：不在 Adapter 层建 pending 表/轮询）
    virtual AsyncCallId async_connect(const ConnectParams& params) = 0;

    // 空闲态断开连接：已装载且已连接、未运行时 teardown 当前控制器，成功返回 true；
    // 未装载/未连接/运行中返回 false。Native 通过重建 Assistant 实例实现（AsstDestroy +
    // AsstCreateEx，已装载资源保留）；Stub 清 connected_ 与待跑任务队列。
    // 断开后下次 /api/connect 或 /api/start 自动连接重新建连。
    virtual bool disconnect() = 0;

    // AsstSetInstanceOption：值域见 InstanceOptionKey 注释；非法值 → false
    virtual bool set_instance_option(InstanceOptionKey key, std::string_view value) = 0;

    // AsstSetConnectionExtras（M2 Native 轮，D-c）：touch mode 对应 control-unit
    // 的附加配置（MaaFw 的 MaaLinuxControlUnit / MumuExtras 的 mumu 路径等）。
    // name 即 touch mode 取值；extras 必须为 JSON 对象（C API 侧 core 非对象
    // 输入行为未定义，适配器层先行校验拦截）。注意 C API 返回 void，此处的
    // false 只代表"校验未过未透传"，透传成功不代表 core 侧配置合法。
    // 时序约束：须在 async_connect 之前调用
    virtual bool set_connection_extras(std::string_view name, const nlohmann::json& extras) = 0;

    // append_task / set_task_params 共用参数契约：对象原样传递，null / discarded
    // 按空对象处理，其他类型拒绝。字段校验归 tasks 注册表，Native 还受 core 校验。
    // AsstAppendTask：非法 type / 参数被拒绝时返回 kInvalidTaskId。
    virtual TaskId append_task(std::string_view type, const nlohmann::json& params) = 0;

    // AsstSetTaskParams：按 task_id 整份替换任务参数（不是增量 patch；缺失字段由
    // core 按各任务默认值重置）。排队中与当前运行中任务可更新；已完成/不存在 id
    // 返回 false。运行中字段是否实际生效由各 core 任务 set_params 决定（部分任务
    // 运行中直接拒绝，部分字段仅排队期生效）。Stub 在出队时固定回放参数，
    // 运行中受理改参但不重排当前链的脚本。
    // 顶层 "enable" 是 core 任务启用位，MaaWeb 队列 enabled 不映射到该字段。
    virtual bool set_task_params(TaskId id, const nlohmann::json& params) = 0;

    // 启动前由 daemon 确认已连接且队列非空。Native 装载后透传 AsstStart，
    // Stub 还会自行检查连接和队列，拒绝未连接、空队列或正在运行的请求。
    virtual bool start() = 0;

    // AsstStop（001 stop 语义：当前链 TaskChainStopped，不发 AllTasksCompleted）
    virtual bool stop() = 0;

    // M3 Start 失败收尾：清空空闲态待跑任务队列（不触发任务链事件、不断开连接）。
    // 运行中拒绝（false）——与 stop() 的"非运行中返回 false"分立：
    // core 侧 AsstStop 在空闲态也清 m_tasks_list，故 Clear 走 AsstStop 但绕过 stop 守卫。
    virtual bool clear_tasks() = 0;

    // 截图：PNG 字节流；未连接/无有效图像 → nullopt。
    // force_refresh=true（默认）：先 AsstAsyncScreencap(block=1) 强制刷新再
    // AsstGetImage；false：直接读 AsstGetImage 缓存帧（不触发新截图）。
    // 注意 core 侧截图失败可能回落为旧帧/黑帧而非 nullopt（与 MaaWpfGui 一致）。
    virtual std::optional<std::vector<std::uint8_t>> screencap(bool force_refresh = true) = 0;
};

} // namespace maaweb::webui::core
