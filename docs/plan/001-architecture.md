# 001 · 架构

> 架构事实来源。与实现冲突时，先裁决本文，再改其中一侧。
> 实现进度（M2 完成 / M3 实现与前端落地，native 收尾冒烟进行中）：webui daemon、HTTP/WS、事件总线、配置、Native/Stub Adapter、`app/` 组合根已落地；M3 tasks 注册表、任务队列读写、类型元数据端点、事件归一化（含运行跟踪与 WS 背压分类）、`POST /api/start` / `POST /api/stop` 与 `GET /api/status` 状态机、daemon 错误体 code 化、`GET /api/screenshot`、`/` 长草页（队列编辑/参数表单/日志流/运行态同步）已落地；M4 entry 双栈（探测已有 daemon / 后台 spawn `--no-gui` / 等端口就绪 / 开窗 / 仅对自启 daemon 优雅停机）与 `POST /api/shutdown` 已落地，托盘待做。

## 进程拓扑

```
      双击 / GUI 模式（默认）                --no-gui 模式
┌───────────────────────────┐      ┌─────────────────────────┐
│ MaaWeb 壳进程（entry）    │      │ MaaWeb daemon 进程      │
│  装配 MaaWebDesktop 库    │      │  装配 MaaWebUI 库       │
│  webview 窗口 / 托盘       │      │  HTTP/WS Server         │
└────────────┬──────────────┘      │  事件总线                │
             │                     │  MaaCoreAdapter          │
             │ spawn (后台)         │   ├ Native (dlopen)     │
             ▼                     │   └ Stub                │
┌───────────────────────────┐      │  配置管理                │
│ MaaWeb daemon 子进程      │◄─────┘
│  = MaaWeb --no-gui        │  loopback HTTP/WS（唯一通道）
│  装配 MaaWebUI 库          │
└────────────┬──────────────┘      ┌─────────────────────────┐
             ▼ Asst* C API         │ MaaWeb --no-gui 直连     │
      MaaCore 动态库 + resource/    │ 任意浏览器（局域网/远程， │
                                     │ token）走同一 API       │
                                     └─────────────────────────┘
```

关键点：

- **单二进制、两套装配栈**：`MaaWeb` 一个可执行文件。双击（默认）→ entry 壳进程后台 spawn `MaaWeb --no-gui` 作为 daemon 子进程（re-exec 自身），等端口就绪后装配 desktop 库开窗；`--no-gui` → 本进程直接装配 webui 库即 daemon，不碰 desktop。两个 SHARED 库按模式各取所需，分发仍是一个文件。
- **daemon 是唯一的业务持有者**（MaaCore 句柄、任务队列、配置、事件总线）。壳与浏览器是同一 API 的两个客户端，无特权通道。
- **崩溃隔离回归**：MaaCore 崩溃只带走 daemon，壳存活可报错/引导重启；壳崩溃 daemon 无感，任务继续执行。
- **生命周期联动**：壳启动时先探测已有 daemon（`GET /api/status`，多开去重，活则直接开窗）；无 daemon 时后台 spawn 自身 `--no-gui` 并等端口就绪；**只对本次壳自启的 daemon** 在壳正常退出/关窗时 `POST /api/shutdown` 优雅停机并等待退出，探测到的已有 daemon（`--no-gui`/其他壳拉起）不受影响；壳被强杀/崩溃时 daemon 独立继续运行。托盘退出复用同一停机端点；关窗缩托盘常驻随托盘轮落地（daemon 继续跑任务）。
- 远程访问即“浏览器客户端 + 非 loopback 绑定 + token”，无额外代码路径。

## webui 内部分层

`MaaWebUI` 共享库只向 `entry` 导出 `run_daemon`、`executable_path`、`resolve_shell_target`、`probe_daemon` 和 `request_daemon_shutdown`。共享库与 `maaweb-tests` 都链接内部静态库 `MaaWebUIInternal`；测试直接编译壳探测和路径入口，无需加载 `MaaWebUI`。

```
webui/
├── include/         # 所有头文件，与 src/ 镜像分层（如 include/main/、include/core/、include/http/）
└── src/
    ├── main/        # entry 之后的进程初始化：日志、信号、等待停机（run_daemon 入口）
    ├── http/        # cpp-httplib 封装（路由注册、静态服务、WS 升级、token 校验）+ REST 端点适配
    │                # （http_api_*：JSON 解析、错误码映射、调用应用操作）；HttpServer 本体仍只消费注入钩子
    ├── bus/         # 事件总线 + 事件归一化：MaaCore 回调 → 归一化事件 → 广播 sink / 落盘 / 监听者
    ├── core/        # MaaCoreAdapter 接口 + Native(dlopen) / Stub 两实现
    ├── tasks/       # 任务队列模型（类型、参数 schema、编排）+ TaskRunTracker + queue_control（运行中队列共享操作）+ connect_request（手动与自动连接共用字段解析和提交）+ start_coordinator（未连接 start 的自动连接→启动编排）
    ├── config/      # config/maaweb.json 读写（防抖落盘、.bak 备份、版本号迁移）
    ├── resources/   # 本地资源/数据只读目录服务（P2.0 起：RecruitTagCatalog 公招 Tag 词典；按文件 mtime/size 指纹缓存，不访问 core 运行时、不走网络）
    └── app/         # 组合根 / 运行时所有者：装载配置与 core、持有全部组件、安装端点、固定启动/停机顺序
```

依赖方向：`app` 是唯一装配点与运行时所有者，依赖并持有 `{ http, bus, tasks, core, config, resources }`；启动装配拆在 `app/daemon_boot`（配置/监听解析、core 探测、静态资源来源）。`DaemonApp` 通过 `app/daemon_context` 的非拥有视图调用各 `http::bind_*_api`，直接将公招词典快照绑定到 `get_resource_recruit_tags`。

`http/http_server` 不依赖业务模块，统一按 `ApiReply` 写入状态码、响应体和 Content-Type。停机请求由服务器返回 202，再由延时线程触发停机回调。`http/http_api_*` 负责请求解析、操作编排与稳定错误码映射，通过注入的 `runtime_mutex` 串行化运行态操作。队列校验/热更新的共享策略在 `tasks/queue_control`，返回结构化 `QueueControlError`，不依赖 HTTP；HTTP 层负责将其映射为错误体。

`bus` 通过注入的广播 sink 与事件监听者向外扇出，不感知 `http`/`tasks`；`core` 与 `config` 不感知上层；`tasks` 依赖 `core::MaaCoreAdapter` 与 `config`（持久化）。`main` 只做进程初始化并把 `DaemonOptions` 交给 `app::DaemonApp`。

## MaaCoreAdapter

接口面收敛为 AsstCaller.h 中 webui 实际需要的子集（异步优先）。M2 定稿签名：

```cpp
struct CoreCallbacks {
    std::function<void(AsstMsgId, std::string_view details_json)> on_message;
};

// 实例选项键数值不在公开 AsstCaller.h 中（core 内部 AsstTypes.h 定义），
// 各 GUI 前端均自带常量副本——本项目同款，见 core/asst_msg.h
enum class InstanceOptionKey : std::int32_t { TouchMode = 2, ClientType = 6 };

struct ConnectParams {                              // 纯透传 AsstAsyncConnect 三参；
    std::string adb_path;                           // client_type / touch_mode 属实例选项，
    std::string address;                            // 经 set_instance_option 在连接前设置，
    std::string config = "General";                 // "先选项后连接"编排归 daemon
};

struct CoreLoadResult {                             // 结构化报错（002 条目③）：
    bool ok;                                        // 禁止半初始化状态
    std::string code;                               // 机器可读（"lib_missing" 等）
    std::string detail;                             // 人读：哪个路径、缺什么、怎么修
};

class MaaCoreAdapter {
public:
    virtual ~MaaCoreAdapter() = default;
    virtual CoreLoadResult load(const CorePaths&) = 0;  // SetUserDir + LoadResource(上级目录)
    virtual std::string version() const = 0;            // AsstGetVersion（Stub 返回 "stub"）
    virtual bool connected() const = 0;                 // AsstConnected（与 running 分立）
    virtual bool running() const = 0;                   // AsstRunning
    virtual AsyncCallId async_connect(const ConnectParams&) = 0; // AsstAsyncConnect(block=0)，≤0 = 提交失败
    virtual bool set_instance_option(InstanceOptionKey, std::string_view) = 0; // TouchMode / ClientType
    virtual bool set_connection_extras(std::string_view, const json&) = 0; // AsstSetConnectionExtras（M2 Native 轮）：name = touch mode 取值，extras 须为对象；连接前调用
    virtual TaskId append_task(TaskType, json params) = 0;  // AsstAppendTask，0 = 拒绝
    virtual bool set_task_params(TaskId, json) = 0;
    virtual bool start() = 0;                         // AsstStart
    virtual bool stop() = 0;                          // AsstStop（非运行中返回 false）
    virtual bool clear_tasks() = 0;                   // M3：空闲态清待跑队列（运行中拒绝）；Start 失败回滚
    virtual std::optional<Image> screencap(bool force_refresh = true) = 0; // 默认 AsstAsyncScreencap(block=1) → AsstGetImage；false 只读缓存帧
};
```

- **类型事实来源**：vendored `AsstCaller.h`/`AsstPort.h` 原样副本位于 `webui/include/core/asst/`（出处与许可证见同目录 README）；`AsstMsg` 数值常量与 `InstanceOptionKey` 数值不在公开头内（core 内部 `AsstMsg.h`/`AsstTypes.h`），由 `core/asst_msg.h` 自带副本。
- **任务参数**：两种 Adapter 的 `append_task` / `set_task_params` 都将 `null` 和 `discarded` 视为 `{}`，对象原样传递，其他类型分别返回 `0` / `false`。Native 还由 MaaCore 校验任务类型和字段。Stub 与任务注册表共用 `core/task_contract.h` 的发布类型表；排队时替换的参数在出队时生效，运行中受理改参但当前链按出队时的参数回放。
- **Native 实现**：`dlopen`/`LoadLibrary` + 函数指针表（参考 MaaUtils `LibraryHolder.hpp`、MAAUnified `MaaCoreBridgeNative` 的符号解析顺序），回调注册在 `AsstCreateEx` 时一次完成。装载序列每步结构化报错（`lib_missing` / `dlopen_failed` / `symbol_missing` / `set_user_dir_failed` / `resource_load_failed` / `create_failed`，禁止半初始化）。**不 dlclose**（M2 裁决）：析构只 `AsstStop` + `AsstDestroy`，句柄泄漏至进程退出——MaaCore 全局静态状态多、teardown 顺序不可控，MaaWpfGui / MAAUnified 先例均为永不卸载；daemon 生命周期 = 进程生命周期，泄漏量恒定。回调 trampoline 只读构造期冻结的 callbacks、不加锁（规则 3 线程边界在 Native 下同样成立）。
- **Stub 实现**：无 core 环境下的全功能假体（假连接、任务进度事件回放），驱动前端开发与 doctest。单回调线程 + 可注入步进间隔（`StubConfig::step_interval`，默认 150ms，测试注 1ms），回放序列对齐真 core 的事实结构（`Assistant.cpp`/`AdbController.cpp`/`AbstractTask.cpp`）；`address == "__fail__"` 为模拟连接失败开关。构建产物两种都带，运行时按"找不到 core 自动降级 + 明确警告"切换。
- **异步结果回传**：统一走回调里的 `AsyncCallInfo` 消息（`async_call_id` 关联调用、`details.ret` 判定成功——MaaMacGui continuation 同款语义），但不在 Adapter 层建 pending 表/轮询：结果原样流出，daemon 侧状态查询走 `connected()`/`running()`。
- **stop 语义**（对齐 `Assistant.cpp:707-744`）：手动 Stop → 在飞 subtask `SubTaskStopped` + 当前链 `TaskChainStopped`，**不发** `AllTasksCompleted`；自然跑完全部链才发 `AllTasksCompleted`（含 `finished_tasks`）。**clear_tasks**（M3）：仅空闲态生效（Native 绕过 stop 守卫调 `AsstStop` 清 `m_tasks_list`；Stub 清 pending），不产生任务链事件；`POST /api/start` 在任何 `append_task` / `start` 失败时用其回滚已追加任务，避免半套队列残留。

## 事件流（回调 → WS）

```
MaaCore 内部线程
  AsstApiCallback(msg, details_json)          ← 只做一件事：投递
        │
        ▼  无锁队列（bus drain 线程消费）
         队列实现：vcpkg concurrentqueue（moodycamel）——
         回调线程仅无锁 enqueue（规则 3），drain 线程 wait_dequeue_timed 阻塞消费
bus: 归一化为 Event{type, payload}
        │
        ├─▶ 注入的广播 sink：由 app 组合根接到 HTTP 层 WS 广播（每连接一个发送队列，慢连接丢弃旧日志事件）
        ├─▶ spdlog 侧：结构化落盘 debug/events.log
        └─▶ 注册的事件监听者：M3 任务状态机等运行时消费者（drain 线程顺序回调，须非阻塞）

WS 消息（M1/M2 已落地，前端消费契约；M3 扩展 task_chain/subtask/completed 负载）：
  外层统一帧 { "type": "<type>", "data": <payload> }（帧序列化收敛于 http 层）
  type = connection   // AsstMsg::ConnectionInfo 展开
       | task_chain   // TaskChain* 开始/完成/出错
       | subtask      // SubTask* → 日志卡片
       | async_call   // 异步连接/截图结果
       | completed    // AllTasksCompleted
       | start_failed // M3.5 自动连接→启动失败（{phase:"connect"|"start",code,params?,why?}，daemon publish）
       | heartbeat    // M1 联调心跳（事件总线条目投递）
  连接建立时服务端不主动发初始帧，前端自拉 REST 快照（见下）
```

背压原则：日志类事件可丢（前端重连即清），状态类事件（connection/task_chain/completed/start_failed）必达且当前值通过 REST 快照接口补发。

core 回调只调用 `EventBus::publish_raw(msg, details_json)` 拷贝并无锁入队。drain 线程用 `bus::EventNormalizer` 将原始消息转换为 `bus::Event`。`app` 将 `TaskRunTracker::observe(type, payload)` 作为观察回调注入归一化器，只有 `task_chain`（除 `extra`）与 `completed` 在扇出前调用它。回调更新运行状态并就地补全负载；返回 `false` 的陈旧事件不广播、不落盘、不通知监听者。

- 所有归一化事件 payload 补 `ts`（daemon 归一化时刻 epoch 毫秒）；`connection`/`async_call` 语义不变。
- `task_chain`：稳定 `action`（`start|completed|error|stopped|extra`）+ `task_chain/task_id/ts`；完成/错误/停止带 tracker 计算的 `duration_ms`，错误带 `error_kind`（core `details.error`），extra 展平 `what/why/params`。空 payload 的 `TaskChainStopped`（core 异常兜底 `{}`）由 tracker 补齐当前链。
- `subtask`：只承载用户可见日志卡片（不再透传全部 raw SubTask*）。负载 `{ts, task_chain, task_id, kind, level, params, source?, details?}`；`kind` 为稳定语义名（如 `stage_drops`、`recruit_result`、`enter_facility`、`mission_started`），前端后续按 `kind` 映射 `Asst.*` 文案与渲染；精选 kind 只发结构化 `params`，未知 `SubTaskExtraInfo` 走 `kind:"core_event"` 并保留 `details`。`SubTaskError` 有精选 `kind` 与通用 `subtask_error` 兜底（`ProcessTask` 子任务失败对齐 WPF：非 `what=="UnknownTask"` 一律过滤不出错误卡——其多为 core 分支探测/翻页未命中如 `SwitchThemeByNameSelectTheme`；例外仅 `Mall` 链且顶层 `first` 含 `VisitBegin` 时发 `mall_visit_ignored`（`warning`）；`UnknownTask` 保持 `unknown_task`）；高频 `ProcessTask` 非精选 `SubTaskStart/Completed` 及 `SubTaskStopped` 过滤，不广播不落盘。`SwitchTheme` 精选日志：`SubTaskCompleted` 在归一化器内按 `taskid` 暂存 `SwitchThemeByNameSelectTheme` 的 `details.result.text`（自身过滤，链结束事件清理），到 `SwitchThemeByNameConfirmTheme` / `AlreadySet` / `Locked` 分别发 `switch_theme_succeeded`（`success`）/ `switch_theme_already_set`（`success`）/ `switch_theme_locked`（`error`），`params` 为 `{theme}`；`SubTaskExtraInfo` 的 `SwitchThemeSkipped` / `SwitchThemeNotFound` 映射为 `switch_theme_skipped`（`info`，空 `params`）/ `switch_theme_not_found`（`error`，`params.theme`）。
- `completed`：`AllTasksCompleted` 汇总 `{ts, task_chain, task_id, finished_tasks, duration_ms, chains:[{task_id, task_chain, status, duration_ms, error_kind}]}`；仅在自然完成时发，Stop 路径只有 `task_chain(stopped)`。
- `GET /api/status` 从 `TaskRunTracker` 读取 `current_chain`（空闲为 `null`）和 `active_tasks`。
- **映射表外 msg**（ReportRequest/InternalError/InitFailed/Destroyed…）与**解析失败/非对象 JSON** → 仅落盘 events.log（`unmapped`/`invalid` 留痕），不广播；有意过滤的噪声不落盘。
- WS 背压按类型分类（M3）：`subtask`/`heartbeat` 可丢，队列满时淘汰最旧可丢帧；`connection`/`async_call`/`task_chain`/`completed`/`start_failed` 为可靠帧，永不静默丢弃；可靠帧积压触及 256 上限时关闭慢连接，客户端重连后按 REST 快照恢复。

## REST API

> 状态列如实标注落地进度；未落地端点保持 `501 {"error":"not_implemented"}` 占位，未知 `/api` 路由返回 JSON 404。

| 方法/路径 | 状态 | 用途 |
| --- | --- | --- |
| `GET /api/status` | 已实现 | core 装载期间返回 503 `core_not_ready`。就绪后返回 200 `{ webui_version, core_mode, core_version, core_loaded, connected, running, starting, current_chain, active_tasks }`；`core_mode = "stub" \| "native"`。`starting=true` 表示正在自动连接并启动任务；`active_tasks` 仅运行中非空，元素 `{ index, type, task_id, status }`（`status = pending \| running \| completed \| error \| stopped`，对应配置队列原下标与 core TaskId 的活动映射，供进度与运行中改参定位）；`current_chain` 由 `TaskRunTracker` 填当前运行链名（空闲为 `null`）。状态推导：`running` → running，否则 `starting` → connecting，否则 `connected` → connected，否则 idle。查询与 start/stop/connect/put_tasks 共用 app 生命周期锁；停止异步完成，受理后 `running` 可能仍为 true |
| `POST /api/connect` | 已实现 | `{ adb_path*, address*, touch_mode?, config?, extras? }`（见下方连接参数规则）→ `202 {call_id}`，结果走 WS `async_call` 帧（`async_call_id` 关联）。空闲时允许重连。错误：`400` JSON 或字段非法、`409 task_running`（运行中或自动连接启动中）、`502 connect_submit_failed`、`503 core_not_ready` |
| `POST /api/disconnect` | M3.5 已实现 | 空闲态断开当前设备连接：生命周期锁内校验 core 就绪 / 未运行且无 auto-start pending / 已连接 → `adapter.disconnect()`（Native：`AsstDestroy` + `AsstCreateEx` 重建实例，已装载资源保留；Stub：清 `connected_` 与待跑队列）→ `200 {"disconnected":true}`；错误：`409 task_running`（运行中或自动连接启动中）/ `409 not_connected` / `502 disconnect_failed` / `503 core_not_ready`。断开后 `status.connected=false`，下次 `/api/start` 按保存配置自动重连，或由连接页显式重连 |
| `GET /api/tasks` / `PUT /api/tasks` | M3 已实现（注册表/队列读写；运行中参数热更新；P1.1 增可选 `name`；013 S1 派生字段清理/注入） | `GET` → `{ queue: [{ type, enabled, params, name? }] }`（读配置 `task_queue`，缺席按 `[]`）；`PUT` 同形整份替换，经任务类型注册表校验并规范化（`enabled` 缺省 `true`、`params` 缺省 `{}`，条目仅允许 `type/enabled/params/name`，`name` 须为字符串，去 `\r`/`\n` 并 trim 后非空才写入、空名省略；未知 params 字段透传；全局派生字段按类型忽略并从规范化 params 中清理；允许空队列、重复 type、保序；`StartUp` 至多一个为前端编排约束，后端不强制拒绝以兼容历史配置）后原子落盘到配置 `task_queue`，响应 `{ queue, live_indices }`。运行中：结构与当前队列不一致（长度/type/enabled/name）→ `409 task_structure_locked`；仅 params 变化时，对启用且仍活动（pending/running）的条目调用 `AsstSetTaskParams` 整份替换参数（下发前注入全局派生字段）并记入 `live_indices`，disabled/已完成条目仅落盘（不记入）；core 拒绝 → `409 task_params_rejected {index,type}` 且不落盘 |
| `PUT /api/tasks/{index}/params` | M3 已实现（运行中改参；013 S1 派生字段清理/注入） | body `{ params: { ... } }`（整份替换 params，非增量 patch；缺失字段由 core 按任务默认值处理）；校验注册表并清理全局派生字段后，运行中对启用且活动（pending/running）条目注入派生字段并调用 `AsstSetTaskParams`，成功响 `{ index, entry, live: true }`；disabled/已完成/无映射条目仅写配置，响应 `live: false`（下次启动生效）；core 返回 false → `409 task_params_rejected` 且不落盘；错误：`400 invalid_task_params` / `400 invalid_task_entry {index,field,reason}` / `404 task_not_found {index}` / `409 task_params_rejected {index,type}` / `500 config_write_failed` |
| `GET /api/tasks/types` | M3 已实现；013 S1 移除派生字段；P2.0 补全 descriptor | `{ types: [{ type, label_key, runtime_params_supported, fields: [{ name, kind, default, required?, values?, min?, max?, runtime_editable }] }] }`；登记 20 个 core 发布类型（含 `VideoRecognition`，不含 `Debug`）；`kind` = `string \| int \| number \| bool \| enum \| string_array \| json`；8 型带字段表（`CloseDown` 与其余 11 型 `fields: []` 表示原始 JSON 对象编辑器）；011 P3.4：`SwitchTheme.themes`（`string_array`，非必填，默认 `[]`，`runtime_editable=false`、`runtime_params_supported=false`），`validate_task_entry` 对缺失的 `themes` 补 `[]`（core `SwitchThemeTask::set_params` 强制要求该键存在），空列表由 core 跳过并回调 `SwitchThemeSkipped`；`runtime_params_supported` / `runtime_editable` 为保守的运行中热更新能力元数据（未标注字段默认仅下次启动生效，最终以 core `set_params` 返回值为准）；全局派生字段（`StartUp/CloseDown.client_type`、`Fight.client_type/server`、`Recruit.server`）不进入 descriptor。P2.0：`Recruit.preserve_tags`（`string_array`）；`Recruit.extra_tags_mode` → `enum [0,1,2]`；`Infrast.drones` → `enum ["_NotUse","Money","SyntheticJade","CombatRecord","PureGold","OriginStone","Chip"]`；`Roguelike.mode` → `enum [0,1,4,5,6,7,10001,20001,30001,30003]`；`Roguelike` 补 `roles` / `core_char` / `use_support` / `core_char_list` / `stop_at_max_level` / `investment_with_more_score` / `investments_count` / `stop_when_investment_full` / `use_nonfriend_support` / `collectible_mode_start_list` / `collectible_mode_roles` / `collectible_mode_core_char_list` / `expected_collapsal_paradigms` / `monthly_squad_auto_iterate` / `monthly_squad_check_comms` / `deep_exploration_auto_iterate` / `start_with_seed` / `blackflow_strategy` / `blackflow_start_animals` / `blackflow_start_rewards` / `blackflow_start_utopia` / `blackflow_start_reward_priority`；`Roguelike.difficulty` 仍为 `int`，主题相关选项由前端静态表提供；字段分组/联动/tooltip 属前端展示元数据（`lib/tasks/param-layout.ts`），不进入 descriptor；`Mall.formation_index` 候选数据源待资源接口 |
| `POST /api/start` | M3 已实现；P1.2 增子集运行 body；M3.5 未连接自动连接 | 生命周期锁内校验 core 就绪 / 未运行且无 auto-start pending → 解析选区并读配置 `task_queue` 按注册表再校验 → 按选区先校验（无 body 或 `{"mode":"all"}` = 跳过 `enabled=false`；`{"mode":"once","index":N}` = 仅运行该条且忽略 `enabled`；`{"mode":"from_here","index":N}` = 从 N 起 `enabled=true` 条目；选区不落盘修改配置；空队列/越界在任何连接尝试之前拒绝）→ **已连接**：`clear_tasks` 清空闲残留 → 按原队列下标顺序 `append_task`（按注册表校验后的 params 在追加前统一注入全局派生字段 `StartUp/CloseDown.client_type`、`Fight.client_type/server`、`Recruit.server`，服务器由客户端类型映射）→ `start`；任一 append/start 失败即 `clear_tasks` 回滚整轮，成功 `202 {"started":true}`（`running` 同步为真，执行异步）；**未连接**：读配置 `connection`（`adb_path`/`address` 必填，`touch_mode` 缺省 `adb`、`config` 缺省 `General`、`extras` 非空对象才透传）与全局 `game.client_type` → 与 `/api/connect` 同一提交编排（选项 → extras → `async_connect`）→ 快照队列与选区，置 `status.starting=true`，成功 `202 {"started":false,"connecting":true,"call_id":N}`；daemon 侧 `StartCoordinator` 监听 WS 同源 `async_call(Connect)`：成功后在 `runtime_mutex` 内按同一编排启动快照队列（此时才置 `running`），连接失败或启动失败清 `starting` 并经 WS `start_failed {phase:"connect"\|"start",code,params?,why?}` 通知；`starting` 期间 `/api/connect` / `PUT /api/tasks*` / 再次 start 均按 `409 task_running` 拒绝；`active_tasks` 只登记本轮选中条目且 `index` 仍为配置队列原下标。错误：`409 task_running` / `409 not_connected`（保留给直接调用语义）/ `409 connection_not_configured`（未连接且已保存 `connection` 缺失或不完整/无效）/ `409 no_enabled_tasks` / `404 task_not_found {index}`（once/from_here 下标越界）/ `400 invalid_start_request`（非法 JSON / 未知 mode / 缺 index）/ `502 connect_submit_failed`（自动连接提交 core 失败）/ `502 task_append_failed`（`params:{index,type}`，index 为原队列下标）/ `502 start_failed` / `500 invalid_task_queue`·`invalid_task_entry` / `503 core_not_ready` |
| `POST /api/stop` | M3 已实现；M3.5 支持取消自动连接启动 | 生命周期锁内：若 auto-start pending 且未运行 → 取消 pending（不启动任务；core 连接请求不可取消，可能稍后自然完成），成功 `202 {"stopping":true,"cancelled":true}`；否则调 `AsstStop`（立即受理、不阻塞等 core 收尾），成功 `202 {"stopping":true}`；`409 not_running`（空闲/自然完成竞态）、`502 stop_failed`（异常拒绝）、`503 core_not_ready`。异步收敛：WS `task_chain(stopped)`（不发 `completed`）→ Tracker 清空 → `status.running=false`、`connected` 保持、`current_chain=null` |
| `POST /api/shutdown` | M4 已实现 | 请求 daemon 优雅停机（与信号处理共用 `ShutdownSignal` 固定停机顺序）；返回 `202 {"shutting_down":true}`（先写回响应，由 `HttpServer` 持有的唯一可 join worker 延时 80ms 去重触发 `ShutdownSignal`，停机/析构时取消并 join 该 worker），壳/托盘退出使用；鉴权沿用 `/api` 规则，任意状态可受理（幂等） |
| `GET /api/screenshot` | M3 已实现 | 同步触发一次新鲜截图（`AsstAsyncScreencap(block=1)` → `AsstGetImage`），成功 `200` 直接返回 PNG 二进制（`Content-Type: image/png`、`Cache-Control: no-store`）；错误统一 JSON：`503 core_not_ready` / `409 not_connected` / `502 screenshot_failed`；任务运行中允许调用。已知限制：core 侧截图失败可能回落为旧帧/黑帧并返回 `200 image/png`（与 MaaWpfGui 一致）。慢截图不持 `runtime_mutex`/adapter 锁，不阻塞 status/stop |
| `GET /api/config` / `PUT /api/config` | M1 已实现；M3 增 `task_queue` 联动校验、运行中改参与 config 错误码；013 S1 增 `game` 校验与客户端类型切换策略 | 配置读写（含 listen 地址、token、全局 `game.client_type`）；PUT 整份替换，响应含 `restart_required`、CLI 覆盖 `warning` 与 `live_indices`；若文档含 `game` 则校验 `client_type` 取值（`Official/Bilibili/YoStarEN/YoStarJP/YoStarKR/txwy`）；若含 `task_queue` 则按任务注册表逐条校验并规范化后落盘（派生字段清理；非数组报 `invalid_task_queue`，`ConfigStore::apply` 同样拒绝）。所有 schema 纯校验（`config::validate_config`）先于断连、热更新等副作用执行，校验失败零副作用。切换 `game.client_type`：运行中或自动连接启动中 → `409 client_type_locked`；空闲已连接 → 先断开旧连接（失败 `502 disconnect_failed` 且不落盘），下次连接/启动按新客户端生效。运行中 `task_queue` 结构变化（含缺席等价空队列）→ `409 task_structure_locked`；仅 params 变化按 `/api/tasks` 同款热更新（活动条目注入派生字段后 `AsstSetTaskParams`，disabled/已完成仅保存；core 拒绝 `409 task_params_rejected` 且不落盘）。错误：`400 invalid_json` / `400 config_not_object` / `400 config_version_invalid {supported}` / `400 config_version_unsupported {version,supported}` / `400 config_listen_missing` / `400 config_listen_invalid` / `400 config_token_invalid` / `400 config_game_invalid` / `400 config_client_type_invalid` / `400 invalid_task_queue` / `400 invalid_task_entry {index,field,reason}` / `409 task_structure_locked` / `409 task_params_rejected {index,type}` / `409 client_type_locked` / `502 disconnect_failed` / `500 config_write_failed` |
| `GET /api/resources/recruit-tags` | P2.0 已实现（011 公招 Tag 字典切片） | 公招 Tag 词典（P2.1 `Recruit` 自动公招及后续公招识别共用候选源；前端 UI 接入留 P2.1）；无请求参数，鉴权沿用 `/api`。按请求时全局 `game.client_type`（经 `config::doc_client_type`）选择本地 `<core_dir>/resource/recruitment.json`（`Official`/`Bilibili`）或 `<core_dir>/resource/global/<client_type>/resource/recruitment.json`（其余客户端）——`resource_dir` 取 `core_probe.found` 时的 `core_probe.dir / "resource"`（`--skip-core` 命中探测目录时同样可用），与 core 进程内实际装载哪份资源解耦。200 → `{ available, source: "base"\|"global"\|"none", client_type, tags: [{ id, client_name, labels: { "zh-cn", "zh-tw", "en-us", "ja-jp", "ko-kr" } }], prefer_tag_ids }`：`tags` 只收客户端 `tags` 对象中 key 非空、value 为非空字符串的条目（按 key 序输出）；`id` = 中文 canonical TagId（`preserve_tags` 元素存值）；`client_name` = 该文件 `tags[id]`（`first_tags` 元素存值，core 按 `get_tag_name` 子串匹配，对齐 WPF `ClientName`）；`labels` 按 WPF `DataHelper.InitRecruitTag` 从 base / `txwy` / `YoStarEN` / `YoStarJP` / `YoStarKR` 五份文件解析，任一语言文件缺失/损坏/缺 key/空值只使该词条该 locale 回退 `client_name`。`prefer_tag_ids` 为 WPF 固定 16 个倾向候选的中文 `id`（`_autoRecruitTagList` 顺序，按 `tags` 过滤）。客户端词条文件缺失/损坏/有效词条为空或 `resource_dir` 不可用 → **HTTP 200 降级** `{ available:false, source:"none", client_type, tags:[], prefer_tag_ids:[] }`，不返回 5xx、无新增错误码；标签文件单独缺失不影响 `available`。缓存：纯同步本地小文件读取（无网络/无后台线程/不写缓存目录），按 5 个相关文件的存在性 + size + mtime 指纹做 per-`client_type` 内存缓存（互斥保护），文件热更或客户端类型切换下一次请求自动生效；纯构建函数 `resources::build_recruit_tags_snapshot` 与带缓存的 `RecruitTagCatalog` 位于 `webui/include/resources/recruit_tag_catalog.h` + `src/resources/recruit_tag_catalog.cpp`。外服 `first_tags` 的 `client_name` 在 core 内匹配 `get_tag_name` 依赖 `003` 的 global 资源叠加（当前 `CoreNative` 只装载基础 `resource/`，见下方说明）；国服 `client_name == id` 不受影响 |
| `POST /api/copilot`、`POST /api/copilot/upload` | 占位 501 `not_implemented` | 计划由 upload 接收并校验作业 JSON，落盘后由 copilot 通过 `{ filename }` 引用。详见 016 |
| `WS /ws/events` | M1/M2 已实现；M3 扩展事件负载与背压分类 | 上节事件流（`task_chain`/`subtask`/`completed` 语义负载；`subtask`/`heartbeat` 可丢、状态类可靠） |

**连接参数规则**：`POST /api/connect` 的请求体与 `POST /api/start` 自动连接读取的 `connection` 块共用以下规则。手动连接字段非法返回 `400` 和下列错误码；自动连接遇到缺失或无效的配置返回 `409 connection_not_configured`。解析不改写已保存的配置。

- `adb_path`、`address` 必须是去除首尾空白后非空的字符串，否则返回 `missing_field`。
- `touch_mode`、`config` 去除首尾空白后透传 core；缺席或空串分别使用 `adb`、`General`。非字符串（含 `null`）分别返回 `invalid_touch_mode`、`invalid_config`。core 拒绝触控模式也返回 `invalid_touch_mode`。
- `extras` 缺席、`null` 或 `{}` 时跳过。仅非空对象在设置实例选项之后、`async_connect` 之前传给 `AsstSetConnectionExtras`，名称取 `touch_mode`。其他类型或适配器拒绝时返回 `invalid_extras`。
- 忽略请求体中的 `client_type`，两条路径均从配置读取全局客户端类型，旧配置回退规则见下方配置 schema。

**运行中改参失败处理**：`PUT /api/tasks`、`PUT /api/tasks/{index}/params` 和 `PUT /api/config` 均先下发、再保存。core 拒绝时停止下发且不写盘（`409 task_params_rejected`）；保存失败时保留原配置（`500 config_write_failed`）。两种情况都按下发的逆序，用原任务 ID 和含派生字段的旧参数恢复本次已受理的条目。补偿尽力执行：任务可能已经结束或拒绝恢复，单项失败只记日志，继续恢复其余项，保留原 HTTP 错误。

鉴权（M1 httplib 装配已实现；M1 前端收尾轮修订）：`set_pre_routing_handler` 单点校验，覆盖 REST（`/api`）与 WS 升级（`/ws`），**静态 SPA 壳放开**——前端产物开源无机密，数据全在 API/WS 鉴权后，远程无凭据冷开由前端门页引导输入 token，而非裸 401；loopback 免验按**请求来源**（`remote_addr` 为回环）而非监听地址；非 loopback 校验 `Authorization: Bearer <token>` **或** `?token=` 查询参数（两者等价——浏览器导航带不了 Authorization 头，desktop 壳与远程页面靠后者）。token 融入三层优先级（CLI `--token` 最高）并首次启动生成写入配置；非回环监听且 token 为空时拒绝启动。

错误体（M3 code 化，全套 REST 端点统一）：`{"error":"<stable_code>","params":{...}}`（无参数时省略 `params`；`params` 只承载下标/类型/版本等动态数据，不承载已渲染文案或 OS 错误详情；人读详情只写 daemon 日志）。尚未落地端点统一 501 占位 `not_implemented`。错误码目录：
- 通用 / HTTP：`invalid_json` / `invalid_start_request` / `unauthorized` / `not_found` / `not_implemented` / `invalid_task_index` / `internal` / `core_not_ready`
- 连接：`missing_field` / `invalid_touch_mode` / `invalid_config` / `invalid_extras` / `connect_submit_failed` / `connection_not_configured`；`task_running` 共用 409
- 配置：`config_not_object` / `config_version_invalid {supported}` / `config_version_unsupported {version,supported}` / `config_listen_missing` / `config_listen_invalid` / `config_token_invalid` / `config_game_invalid` / `config_client_type_invalid` / `config_write_failed` / `invalid_task_queue` / `invalid_task_entry {index,field,reason}`
- 任务队列 / 状态机：`not_connected` / `task_running` / `not_running` / `no_enabled_tasks` / `task_append_failed {index,type}` / `start_failed` / `stop_failed` / `disconnect_failed` / `invalid_task_params` / `task_not_found {index}` / `task_structure_locked` / `task_params_rejected {index,type}` / `client_type_locked` / `screenshot_failed`

`PUT /api/config` 若含 `task_queue` 字段先走同一注册表校验（条目错误同款 envelope，缺席兼容）。`ConfigStore::ApplyResult` 返回 `code`/`params`（人读 `error` 仅供日志），`load_and_init()` 的启动拒启 detail 不变。前端 `lib/api/error-message.ts` 统一 `code → Message` 映射：连接专属码沿用 `Web.Connection.Error.*`，共享/配置/任务/HTTP 错误用 `Web.Error.*`（含 `screenshot_failed`），`invalid_task_entry.reason` 走 `Web.Error.TaskReason.*`，未知码/非 JSON/网络异常有兜底文案。

## 配置 schema（M1 落地，M2 增 `connection.extras`，013 S1 增全局 `game.client_type`）

`config/maaweb.json`，顶层带 `version` 字段：

```jsonc
{
  "version": 1,
  "listen": { "host": "127.0.0.1", "port": 9527, "token": "…" },
  "game": { "client_type": "Official" },
  "connection": { "adb_path": "", "address": "", "touch_mode": "adb", "extras": {} },
  "task_queue": [ { "type": "Fight", "enabled": true, "params": {}, "name": "1-7 刷铁" } ],
  "gui": {}
}
```

- `connection`：自动连接时按上方连接参数规则解析。MaaFw 的 `control_unit` / wlr socket 等依赖 `extras`；前端清空 extras 时删除该键。
- `game.client_type`（013 S1）：全局游戏客户端类型，单一事实来源；合法取值 `Official` / `Bilibili` / `YoStarEN` / `YoStarJP` / `YoStarKR` / `txwy`（对齐 MaaWpfGui `ClientTypeExtension.ToCustomString`）。服务器映射：`Official`/`Bilibili -> CN`、`YoStarEN -> US`、`YoStarJP -> JP`、`YoStarKR -> KR`、`txwy -> ZH_TW`。连接实例选项、`/api/connect`、自动连接与任务参数派生（`StartUp/CloseDown.client_type`、`Fight.client_type/server`、`Recruit.server`）统一经 `config::doc_client_type` 读取。
- 旧 `connection.client_type`：**不自动迁移**（暂不加配置迁移/版本变更）；仅当 `game.client_type` 缺失/非法时作只读兼容回退，`game.client_type` 存在时被忽略；设置页保存 `game` 或连接表单在已有 `game` 时会清理该旧键。任务 params 中旧的 `client_type`/`server` 在注册表校验时忽略并清理，daemon 在启动/追加/热更新前按全局值覆盖注入。
- 客户端类型切换运行时策略：任务运行中或自动连接启动中拒绝修改（`409 client_type_locked`）；空闲已连接时变更会断开当前连接，下次连接/启动按新客户端生效；当前资源装载尚未按客户端分组加载 global 资源，后续引入客户端专属资源加载时需在同一策略下补资源重载或重启提示。只读词典接口 `GET /api/resources/recruit-tags` 直接按配置读取对应文件，不等待 core 资源重载即可切换词条；而外服 `first_tags` 在 core 内匹配 `get_tag_name` 仍依赖上述 global 资源叠加落地（见 003「多客户端类型资源切换」与 011 P2.1 说明）。

- 默认路径 `<可执行文件同目录>/config/maaweb.json`（`--config` 覆盖）；数据根目录同为可执行文件同目录，`logs/maaweb.log` 放主日志、`debug/events.log` 放事件流、`cache/` 与 `debug/asst.log` 归 core 使用。
- 落盘：`PUT` 前滚动 `.bak`、tmp+rename 原子替换、POSIX 0600；未知字段原样透传。启动时主文件损坏优先采纳 `.bak` 回写，双坏拒启。
- 迁移策略：`version` 不识别即拒绝启动并报错，不做静默猜测。
- WPF 导入器（P1）：存在 `maaweb.json` 时不读旧文件；否则提示一次性导入 `gui.json` / `gui.new.json`（规划归 018 配置管理/导入导出）。
- **规划中的 schema 扩展**（落地前先同步本文件与 `version`/迁移策略，不改变未知字段透传原则）：`connection` 扩展（`004`：`config`、`address_history`、重连/adb 选项等）；任务级 GUI 状态与 `ClearTaskData`（`011` P2.5、`013` S2）；`copilot`（`016`）；工具箱 `tools.*`（`017`）；`startup`/`game.runtime`/`notifications`/`third_party` 扩展/`remote_control`/`gui.performance`/配置档案（`018`）；日报存储/配置（`019`）；`update` 域与凭据加密（`020`）。

## core 装载约定

查找顺序（与配置三层优先级原则一致，CLI 显式最高）：`--core-dir` 启动参数 → `MAA_CORE_DIR` 环境变量 → 可执行文件同目录。
目录内应含 `MaaCore.dll`/`libMaaCore.so` 与 `resource/`；`AsstSetUserDir` 指向用户数据目录，`AsstLoadResource` 传 resource 的**上级目录**。资源按客户端分组/平台差异加载（含 PC 模式 `platform_diff/PC/resource` 与外服 `platform_diff/PC/global/<client>/resource`）的规则与重载/重启策略见 `013` S4、`004` C3 与 `020`，落地前补入本文件 core 装载说明。
任一环节失败 → 结构化错误（哪个路径、缺什么、怎么修），禁止半初始化状态。
探测结果经 `CoreDirProbe` 携带 `lib_path`（命中目录内的动态库完整路径，符号链接原样保留），Native 装载直接消费（002 条目②）。
降级链（M2 Native 轮定稿，裁决 D-a）：`--skip-core` 显式 Stub；**`--core-dir` 显式给出时独占候选链**（CLI 显式即整体覆盖，不做链内回落），探测或装载失败一律拒启——显式意图不容静默回落；非 skip 自动探测（env / exe 同目录）命中后 `dlopen` → 失败警告 + 降级 Stub，未命中警告 + 降级 Stub；降级事实经 `core_mode` 如实上报。

## desktop 模块结构

M4 窗口、DevTools、entry 探测/spawn/退出联动已落地，托盘待接入。WebView 依赖由仓库内 overlay port 固定上游 master commit 并提供 `webview::core_static`（`find_package(webview CONFIG REQUIRED)`，见 000 D22），`desktop` 直接链接该 target；Windows 的 WebView2 头文件来自 vcpkg `webview2-sdk`，禁止 configure 期 FetchContent。壳侧探测/开窗目标解析由 `libMaaWebUI` 导出（`main/shell_target.h`：只读三层配置解析 `resolve_shell_target` + `probe_daemon` + `request_daemon_shutdown`；`main/paths.h`：可执行文件路径），后台进程平台封装在 `entry/src/daemon_process.*`，desktop 库仍只负责窗口不读取配置/token。

```
desktop/
├── include/desktop/        # export.h（SHARED 导出宏）/ shell.h（ShellOptions + run_shell）
└── src/
    ├── shell.cpp           # 窗口生命周期：zserge-webview，完整 URL 指向 webui；只接受 http(s) 绝对地址
    ├── devtools.cpp        # MAAWEB_DEVTOOLS 严格等于 "1" 时向 webview_create 传 debug
    ├── tray/               # 规划：win32 / gtk / mac 三文件，接口收敛为 TrayMenu 描述
    └── notify/             # 规划：WinRT Toast / libnotify / UserNotifications
```

当前窗口固定标题 `MaaWeb`、初始 1280×800、单窗口可缩放；不做窗口位置记忆、托盘、自动打开 DevTools 或远程调试端口。关闭窗口结束壳进程：仅当 daemon 为本次壳自启时发送 `POST /api/shutdown` 并等待退出；已有 daemon 不联动。

托盘菜单动作 = 调 webui REST（Start/Stop/显示/退出），desktop 不自持状态。

## front 模块结构

```
front/
├── components.json          # shadcn-svelte 配置（nova 风格、neutral 基色、lucide 图标）
├── vite.config.ts            # dev 代理：/api、/ws → webui daemon
└── src/
    ├── main.ts / App.svelte  # SPA 入口，挂载 sv-router
    ├── app.css               # Tailwind 4 + shadcn 主题变量（oklch，亮/暗双主题）+ Noto Sans 变量字体
    ├── routes/               # sv-router 文件路由（index、copilot、debug、tools/{layout,recruit,operbox,depot,gacha,peep,minigame}、settings/{game,connection,appearance,advanced}；路由表由 Vite 插件构建期生成；规划新增 tools/tutorial-challenge 与设置分区见 017/018，落地后同步）
    └── lib/
        ├── api/              # daemon 客户端单例：client.ts（含 apiFetchBlob 截图）、error-message.ts（code→i18n）、token.ts、ws.svelte.ts（WS 重连）、status.svelte.ts（快照）、connect.svelte.ts（连接会话；不含 client_type，由全局设置注入）、connect-call.ts（连接提交 + async_call 定音）、tasks.svelte.ts（队列会话：描述符/队列/dirty/保存/start/stop/运行态轮询，条目重命名/复制/删除/拖拽重排 `reorderTask`）、run-log.svelte.ts（日志 store：环形缓冲 1000，重连清空）、debug-events.svelte.ts、types.ts
        ├── tasks/            # 前端任务逻辑：task-entry.ts（条目展示名/重命名规范化/复制命名）、param-schema.ts（descriptor 字段校验 / 标签与枚举文案）、param-layout.ts（常规/高级分组、字段联动显隐/禁用、tooltip 键、主题相关动态候选项）、param-form-status.svelte.ts（草稿错误桥）、log-format.ts（时长格式）
        ├── tools/            # 小工具会话：peep.svelte.ts（牛牛监控：自动连接、目标 FPS 拉帧循环、失败重试与停止）
        ├── components/       # layout/（应用壳导航）、auth-gate、connection-dot、tasks/（queue-list、queue-item、param-form、param-*-field（含 param-difficulty-field）、raw-params-editor、log-view、log-card、run-summary）、tools/（peep-panel、tool-placeholder）、ui/（shadcn-svelte 组件按需引入）
        ├── i18n/             # 手写 i18n：index.svelte.ts（t/tm/locale/时间格式）+ locales/{zh-cn,en-us}.ts + README（D21）
        ├── nav.ts            # 应用级导航单一数据源（桌面 Tabs 与移动 Drawer 共用）
        └── utils.ts          # cn() 等 shadcn 工具
```

- **UI 栈（D18）**：Tailwind CSS 4（`@tailwindcss/vite`，CSS-first 配置）+ shadcn-svelte。组件源码按需拷入 `$lib/components/ui`，不依赖运行时组件库；bits-ui 为无头底座，`shadcn-svelte` / `tailwind-variants` / `tw-animate-css` / `mode-watcher` 随附。
- **i18n（D21）**：手写 `lib/i18n/`（模块级 `$state` locale + 类型化扁平字典），模板直接 `t(key, params)`；运行时状态存 `Message`（`{ key, params }`）而非已渲染文本，语言切换即时生效。键规范：与 MaaWpfGui 概念一致时复用其键名与译文（`scripts/extract-wpf-i18n.mjs` 按需抽取，AGPL-3.0 归属随键保留），Web 专属文案用 `Web.*`；daemon API 错误码文案归 `Web.Error.*`（连接专属沿用 `Web.Connection.Error.*`，任务校验 reason 用 `Web.Error.TaskReason.*`）；`zh-cn` 为基准、`en-us` 由类型约束键齐全；`pnpm i18n:check` 校验键集合与 `{key=}` 嵌套引用（并入 `pnpm check`）；偏好存 `localStorage["maaweb.locale"]`，同步 `<html lang>`。daemon 错误体 code 化已于 M3 落地。
- **路由**：sv-router 文件路由（`sv-router/generated`），保持纯 Vite SPA，不引入 SvelteKit，与 D4 一致；设置页为子路由布局（`/settings` 重定向到连接分区）。
- **运行设置页（013 S1）**：`settings/game.svelte` 持有全局 `game.client_type` 下拉与保存（`PUT /api/config`）；切换后刷新 status（空闲已连接会被 daemon 断开）。任务页不出现客户端类型/服务器字段；任务参数中的派生字段由 daemon 注入。
- **连接页（M2 已落地；013 S1 移除客户端类型字段）**：`settings/connection.svelte` 表单 + 连接会话单例 `lib/api/connect.svelte.ts`——提交走 `POST /api/connect`（daemon 读取全局 `game.client_type`），结果按 `call_id` 关联 WS `async_call` 帧定音，`connection` 帧作过程日志，成功后 `GET → merge → PUT` best-effort 持久化 `connection`（含可选 `extras` 对象；已有 `game.client_type` 时清理旧 `connection.client_type`）；Stub 模式显示演示横幅；外观页含亮/暗切换。更丰富的连接配置对齐见 `004-connection-settings.md`；设置页壳层/全局设置/配置档案等规划见 `018-global-settings-parity.md`。
- **长草页 `/`（M3 已落地；M3.5 开始时自动连接）**：三栏 master-detail（左栏队列 + LinkStart/Stop、中栏选中任务参数表单、右栏日志流；移动端上下堆叠）；参数表单 P2.0 起按 `(type, field)` 展示元数据分区（常规设置 / 高级设置 Tabs，对齐 WPF 常规/高级切换；无高级字段的任务保留并禁用高级 Tab，切换条目重置回常规）、按当前参数执行显隐/禁用联动并显示字段 tooltip；非空 descriptor 类型另有「高级：编辑原始 JSON」折叠区（收进高级 Tab；高级 Tab 不可用时回退到常规 Tab）复用 `RawParamsEditor`；队列条目对齐 WPF：行内 hover/聚焦区仅复制/重命名/删除（齿轮常驻），上移/下移在右键菜单，并支持原生拖拽重排（带落点指示，运行中锁定；`tasksSession.reorderTask` 同步维护选中项与条目状态）；`tasksSession` 统一显式保存（dirty + `PUT /api/tasks`，运行中 params-only 热更读 `live_indices`）、Start/Stop 与 WS `task_chain`/`completed` 链级状态，running 期间 3s 轮询 `GET /api/status` 补 `active_tasks`/`current_chain`（`running` 翻 false 即停，WS 重连自拉 status + 队列对齐）；`runLog` 在 App boot 常驻订阅 `subtask`/`task_chain`/`completed`，日志流虚拟滚动，`stage_drops`/`recruit_result` 两处特化。**开始时自动连接（M3.5）**：未连接点击 Start 走 `POST /api/start` 的 connecting 分支（202 + `status.starting=true`），按钮切换为「取消连接」（走 `/api/stop` 取消 pending），连接/启动失败由 WS `start_failed` 提示（连接阶段带 `why`）；`tasksSession.linking` 期间锁定队列结构与保存、按 3s 轮询 / `task_chain` / `start_failed` 收敛；`connection_not_configured` 复用「前往连接设置」引导。日志面板右上角提供「断开连接」按钮（对齐 WPF 长草页右上角）：仅已连接时显示，运行中/连接中/启动中禁用，`tasksSession.disconnect()` 调 `/api/disconnect` 后拉 status 对齐，下次 Start 自动重连。
- **小工具页 `/tools`（M3 追加，文件路由）**：`tools/layout.svelte` 顶部工具 Tab（对齐 WPF `ToolboxView` 顺序：公招识别 / 干员识别 / 仓库识别 / 牛牛抽卡 / 牛牛监控 / 牛杂），子路由 `tools/{recruit,operbox,depot,gacha,peep,minigame}.svelte`，`/tools` 重定向 `/tools/peep`；窄屏 Tab 栏横向滚动并自动把选中项滚入可视区。首版仅 `peep` 可用：`PeepPanel` + `tools/peep.svelte.ts` 复用 `GET /api/screenshot`（Blob → `createImageBitmap` → canvas），未连接时按配置 `connection` 自动 `POST /api/connect` 并等 WS `async_call` 定音；目标 FPS 1–60 存 `localStorage["maaweb.peep.targetFps"]`；停止、切换工具或离开页面仅中止拉帧（`AbortController`），不停止任务、不断开连接；其余工具为 `tool-placeholder`。**最新 WPF 已增至 7 Tab（新增教程关卡 `TutorialChallenge`），完整对齐计划（含 `tutorial-challenge` 路由、识别三页、MiniGame/生息演算/卫戍协议、教程关与牛牛币商城）见 `017-toolbox-parity.md`；落地时同步本段与路由表。**
- **开发流**：`pnpm dev` 由 Vite 将 `/api`、`/ws` 代理至 webui daemon，目标地址可用环境变量 `MAAWEB_DEV_SERVER` 覆盖（默认 `http://127.0.0.1:9527`）；`pnpm build` 产物 `front/dist` 交 webui 静态挂载。
- **发布形态（D19）**：`MAAWEB_EMBED_FRONT=ON` 构建经 CMakeRC（vcpkg `cmakerc`，OBJECT 库 PRIVATE 链入）把 `front/dist` 编入 `libMaaWebUI`（preset `vcpkg-embed`）；`front/dist` 残缺即 configure 报错。运行时来源解析序：`MAAWEB_FRONT_DIR`（env 逃生口，指向不存在即拒启）> 嵌入资源 > 目录搜索链（仅未嵌入构建可达）。嵌入模式以 catch-all GET/HEAD 处理器直读内存 FS（httplib mount 只认文件系统；注册序在 `/api` `/ws` 具体路由之后），SPA fallback 语义与 Q4a 对齐；缓存头 `assets/*` immutable（文件名含内容 hash）、`index.html` 及其余 no-cache。
- 日志流长列表使用 `@tanstack/svelte-virtual` 虚拟滚动（M3 已落地）。

## 技术事实备查

- MaaCore = `Asst*` C API（`include/AsstCaller.h`），SHARED 动态库；本仓库**不是** MaaFramework 的 `Maa*` API。
- 回调为创建实例时注入的单函数，消息 = `AsstMsgId` + JSON 详情字符串；`AsstMsg` 枚举见 `src/MaaCore/Common/AsstMsg.h`。
- 任务类型全集（`AsstAppendTask` 的 `type` 串）参考 `src/MaaWpfGui/Services/MaaService.cs` 的 `AsstTaskType`。
- cpp-httplib 为阻塞 I/O、一线程一连接；本场景连接数个位数，可接受，但 handler 内禁止长阻塞（长操作一律异步 + WS 回报）。
