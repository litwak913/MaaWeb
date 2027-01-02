# 001 · 架构

> 架构事实来源。与实现冲突时，先裁决本文，再改其中一侧。
> 进度：M0–M3 已完成。M4 已实现双模式启动、WebView 窗口、DevTools、`/api/shutdown`、Windows/Linux 托盘和 Copilot 单作业流程。剩余真机验证和 M4 待办见 [MVP 里程碑](002-mvp.md)。

## 进程拓扑

```
MaaWeb 壳进程（默认）── HTTP/WS ──┐
                                  ├─▶ MaaWeb --no-gui（daemon）
浏览器 ──────────────── HTTP/WS ──┘     └─ MaaCoreAdapter
                                           ├─ Native → MaaCore 动态库 + resource/
                                           └─ Stub
```

关键点：

- **启动与加载**：`entry` 同时链接 `MaaWebUI` 和 `MaaWebDesktop`。系统加载器在 `main` 前装入两库及其链接依赖。`--no-gui` 分支直接调用 `run_daemon`，不调用 `run_shell`，缺少桌面库仍可能导致启动失败。按模式加载见[库加载计划](022-library-loading-checks.md)。
- **壳的连接目标**：`resolve_shell_target` 将空 host 或 `0.0.0.0` 映射到 `127.0.0.1`，`::` 映射到 `::1`，其余 host 原样使用。有 token 时，探测、控制与停机请求带 Bearer 头；仅当目标不属于 `127.0.0.1`、`::1`、`localhost` 时，窗口 URL 才附加编码后的 `?token=`。
- **daemon 是唯一的业务持有者**（MaaCore 句柄、任务队列、配置、事件总线）。壳与浏览器是同一 API 的两个客户端，无特权通道。
- **崩溃隔离回归**：MaaCore 崩溃只带走 daemon，壳存活可报错/引导重启；壳崩溃 daemon 无感，任务继续执行。
- **生命周期联动**：壳启动时先探测已有 daemon（`GET /api/status`，多开去重，活则直接开窗）；无 daemon 时后台 spawn 自身 `--no-gui` 并等端口就绪；**只对本次壳自启的 daemon** 在壳正常退出/关窗时 `POST /api/shutdown` 优雅停机并等待退出，探测到的已有 daemon（`--no-gui`/其他壳拉起）不受影响；壳被强杀/崩溃时 daemon 独立继续运行。托盘真退出复用 `run_shell` 返回后的 `OwnedDaemon` 停机链；启用关窗常驻时（只隐藏窗口、不结束 `run_shell`，daemon 继续跑任务，托盘“退出”才走真退出链）。
- 远程访问即“浏览器客户端 + 非 loopback 绑定 + token”，无额外代码路径。

## webui 内部分层

`MaaWebUI` 共享库只向 `entry` 导出 `run_daemon`、`executable_path`、`resolve_shell_target`、`probe_daemon`、`request_daemon_start`、`request_daemon_stop` 和 `request_daemon_shutdown`（`desktop` 不直接链接 `MaaWebUI`）。共享库与 `maaweb-tests` 都链接内部静态库 `MaaWebUIInternal`；测试直接编译壳探测和路径入口，无需加载 `MaaWebUI`。

```
webui/
├── include/         # 所有头文件，与 src/ 镜像分层（如 include/main/、include/core/、include/http/）
└── src/
    ├── main/        # entry 之后的进程初始化：日志、信号、等待停机（run_daemon 入口）
    ├── http/        # cpp-httplib 封装（路由注册、静态服务、WS 升级、token 校验）+ REST 端点适配
    │                # （http_api_*：JSON 解析、错误码映射、调用应用操作）；HttpServer 本体仍只消费注入钩子
    ├── net/         # 出站 HTTP 同步传输（HttpTransport / CurlHttpClient）与异步投递（HttpQueue）
    ├── bus/         # 事件总线 + 事件归一化：MaaCore 回调 → 归一化事件 → 广播 sink / 落盘 / 监听者
    ├── core/        # MaaCoreAdapter 接口 + Native(dlopen) / Stub 两实现
    ├── tasks/       # 任务队列模型、运行跟踪、队列控制、连接与启动编排、report_handler（第三方上报）、infrast（基建方案参数规范化与展开）、entry_decision（027 决策协议）、record_writer（027 执行记录写回）
    ├── schedule/    # 日程内核（027）：游戏历与墙钟纯函数、门控/时段/记录 due 原语、执行记录形态、预览聚合；只依赖 util 与 nlohmann，不触碰 core、不落盘、不起线程
    ├── config/      # config/maaweb.json 同步原子落盘、.bak 滚动备份与恢复、version 校验
    ├── resources/   # 本地资源目录与活动数据（RecruitTag/Operator/Item/StageCatalog、StageActivitySource、InfrastPlanStore）；本地目录不访问 core 运行时或网络，联网活动数据仅经 net::HttpTransport
    ├── recognition/ # 公招、干员、仓库识别事件处理与分客户端快照
    ├── util/        # 系统时钟（util/clock，Unix 毫秒）与文件工具（util/file_io），含限长读取、JSON 读取、跨平台原子写（tmp+rename/0600/可选 .bak）、文件指纹与 mtime
    └── app/         # 组合根 / 运行时所有者：装载配置与 core、持有全部组件、安装端点、固定启动/停机顺序
```

顶层 `common/` 同样是不依赖业务模块的叶子模块：`MaaWebCrash` 提供固定缓冲崩溃日志格式化与平台崩溃处理器，只使用系统接口，由 `entry` 与 `MaaWebUIInternal` 静态链接。它不依赖 spdlog、`std::filesystem` 或 webui；处理器内不分配内存、不加锁，安装入口接收平台原生路径。同一链接副本首次成功的非空路径固定落盘目标，后续安装只重新挂接系统处理器；entry 与 webui 各自持有副本，系统层面后安装者生效。

依赖方向：`util` 是不依赖业务模块的底层叶子工具，供各模块共用（配置 `.bak` 恢复与 token 语义仍留在 `config`）。`schedule`（[027](027-schedule-kernel.md)）是只依赖 `util` 与 nlohmann 的叶子模块，供 `config`、`resources`、`tasks` 与 `http` 使用，自身不触碰 core、不落盘、不起线程。`resources/stage_catalog` 保留 `resources::yj_day_*` 兼容别名指向同一实现。`app` 是唯一装配点与运行时所有者，依赖并持有 `{ http, bus, tasks, core, config, resources, recognition }`，独占 [RecordWriter](../../webui/include/tasks/record_writer.h) 及其写回线程；启动装配拆在 `app/daemon_boot`（配置/监听解析、core 探测、静态资源来源）。`DaemonApp` 通过 `app/daemon_context` 的非拥有视图调用各 `http::bind_*_api`，只读目录通过 `bind_resources_api` 单独注入，不持有任务运行锁。

`http/http_server` 不依赖业务模块，统一按 `ApiReply` 写入状态码、响应体和 Content-Type。停机请求由服务器返回 202，再由延时线程触发停机回调。`http/http_api_*` 负责请求解析、操作编排与稳定错误码映射，通过注入的 `runtime_mutex` 串行化运行态操作。`tasks/queue_control` 负责整份配置写入前的校验与规范化，也负责已存队列读取和热更新。前者通过 `config::ApplyResult` 报错，后两者使用 `QueueControlError`，均由 HTTP 层映射为错误体。

`net/http_client` 封装所有 C++ 生产代码的出站 HTTP（D23）。`MaaWebUIInternal` 私有链接 vcpkg 的 `CURL::libcurl`，仅 `net/` 使用 libcurl API。每次 `send` 同步执行一次请求，无重试；HTTP 状态与传输错误分开返回，消费完整响应体前须检查 `body_truncated`。默认验证 TLS 证书与主机名、读取环境代理、不跟随重定向。`main/shell_target` 的探测、控制与停机请求始终直连，避免经代理转发 Bearer 凭据。请求日志仅含方法、协议与主机、状态、错误码、耗时。cpp-httplib 用于入站服务和测试。

`net/http_queue` 通过注入的 `HttpTransport` 异步投递允许重试的请求（[015-B](archive/015-outbound-http-queue.md)）。默认单 worker、64 个待发项，满时淘汰最旧待发项。调用方提供有序目标列表、重试策略与可选结果回调；队列负责退避、回退和有限排空，不依赖 `tasks`、`config` 或 `bus`。停机时先拒收并丢弃待发项，默认给在途任务 2 秒，随后请求取消并等待 worker 退出。`ReportRequest` 业务接入见 015-C。

`tasks/report_handler` 在总线启动前注册，按客户端类型和上报目标筛选 `ReportRequest`，通过 `HttpQueue` 发送。`txwy` 跳过企鹅；一图流不转发企鹅的 `Authorization: PenguinID …`。企鹅仅在 HTTPS 主机精确匹配 `penguin-stats.io` 时追加 `.cn` 备用目标。配置写回由独立线程完成，drain 线程通过原子快照读取 `txwy` 状态。libcurl 初始化失败则禁用上报，daemon 仍启动。停机先停止入站服务、启动协调器、心跳和 core，再停止出站队列并等结果回调退出，最后排空总线、结束 ID 写回线程。停机期间迟到的上报允许丢弃。

`bus` 通过注入的广播 sink 与事件监听者向外扇出，不感知 `http`/`tasks`；`core` 与 `config` 不感知上层；`tasks` 依赖 `core::MaaCoreAdapter` 与 `config`（持久化）。`main` 只做进程初始化并把 `DaemonOptions` 交给 `app::DaemonApp`。

## MaaCoreAdapter

接口签名、参数类型与 `InstanceOptionKey` 以 [maa_core_adapter.h](../../webui/include/core/maa_core_adapter.h) 为准。消息常量见 [asst_msg.h](../../webui/include/core/asst_msg.h)，上游 C API 声明见 [asst/](../../webui/include/core/asst/)。

| 方法 | 调用约束与结果 |
| --- | --- |
| `load` | Native 设置用户目录，向 `AsstLoadResource` 传入 `resource/` 的上级目录，再创建实例。失败返回 `code` 与 `detail`，不发布半初始化实例。 |
| `mode`、`version` | 用 `mode` 区分 `native` 与 `stub`，`version` 仅提供版本信息。 |
| `connected`、`running` | 连接与运行状态独立查询。 |
| `set_instance_option`、`set_connection_extras` | daemon 先设置触控模式和客户端类型，再按需下发 `extras` 对象。名称默认取 `touch_mode`，仅在非 MaaFw 模式下对[指定模拟器](#连接参数)取 `config`。Native 返回成功仅表示已透传。 |
| `async_connect` | 非阻塞提交，返回正数表示受理。按 `AsyncCallInfo.async_call_id` 关联结果，用 `details.ret` 判断成败。 |
| `disconnect` | 仅已连接且空闲时允许。Native 重建实例并保留已加载资源；Stub 清除连接状态与待跑队列。 |
| `append_task`、`set_task_params` | 追加失败返回 `0`；按任务 ID 整份替换参数，失败返回 `false`。两者将 `null` 和 `discarded` 视为 `{}`，其余只接受对象。 |
| `start` | daemon 先确认已连接且有待执行任务。追加或启动失败时用 `clear_tasks` 回滚。 |
| `stop` | 仅运行时受理，状态异步收敛。手动停止当前链发 `TaskChainStopped`，只有自然完成才发 `AllTasksCompleted`。 |
| `clear_tasks` | 仅空闲时清待跑队列，保留连接，不发任务链事件。Native 调用 `AsstStop`，绕过 `stop` 的运行态检查。 |
| `screencap` | 返回 PNG 字节或空值。Native 默认先阻塞刷新再取图，`force_refresh=false` 仅读缓存；刷新失败时 core 可能返回旧帧或黑帧。 |

- **改参生效时机**：Native 由 MaaCore 校验类型、字段并决定运行中哪些参数可生效。Stub 与任务注册表共用 `core/task_contract.h` 的发布类型表，按出队时的参数回放当前链。
- **Native 实现**：`dlopen`/`LoadLibrary` + 函数指针表（参考 MaaUtils `LibraryHolder.hpp`、MAAUnified `MaaCoreBridgeNative` 的符号解析顺序），回调注册在 `AsstCreateEx` 时一次完成。装载序列每步结构化报错（`lib_missing` / `dlopen_failed` / `symbol_missing` / `set_user_dir_failed` / `resource_load_failed` / `create_failed`，禁止半初始化）。**不 dlclose**（M2 裁决）：析构只 `AsstStop` + `AsstDestroy`，句柄泄漏至进程退出——MaaCore 全局静态状态多、teardown 顺序不可控，MaaWpfGui / MAAUnified 先例均为永不卸载；daemon 生命周期 = 进程生命周期，泄漏量恒定。回调 trampoline 只读构造期冻结的 callbacks、不加锁（规则 3 线程边界在 Native 下同样成立）。
- **Stub 实现**：无 core 环境下的全功能假体（假连接、任务进度事件回放），驱动前端开发与 doctest。单回调线程 + 可注入步进间隔（`StubConfig::step_interval`，默认 150ms，测试注 1ms），回放序列对齐真 core 的事实结构（`Assistant.cpp`/`AdbController.cpp`/`AbstractTask.cpp`）；`address == "__fail__"` 为模拟连接失败开关。构建产物两种都带，运行时按"找不到 core 自动降级 + 明确警告"切换。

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
        └─▶ 注册的事件监听者：M3 任务状态机等运行时消费者（drain 线程顺序回调，须非阻塞）；执行记录写回监听者（drain 线程只入槽，落盘由独立线程完成）

WS 消息（M1/M2 已落地，前端消费契约；M3 扩展 task_chain/subtask/completed 负载）：
  外层统一帧 { "type": "<type>", "data": <payload> }（帧序列化收敛于 http 层）
  type = connection   // AsstMsg::ConnectionInfo 展开
       | task_chain   // TaskChain* 开始/完成/出错/停止/额外信息
       | subtask      // SubTask* → 日志卡片
       | async_call   // 异步连接/截图结果
       | completed    // AllTasksCompleted
       | recruit | operbox | depot  // 三类识别进度与快照提交结果
       | report_failed // 企鹅最终投递失败（{ts,subtask,host,attempts,status?,error?}）
       | start_failed // M3.5 自动连接→启动失败（{phase:"connect"|"start",code,params?,why?,run_source?,tool_type?}，daemon publish）
       | heartbeat    // M1 联调心跳（事件总线条目投递）
  连接建立时服务端不主动发初始帧，前端自拉 REST 快照（见下）
```

**WS 背压**：每个连接独立排队。`subtask`、`heartbeat` 可丢；`connection`、`async_call`、`task_chain`、`completed`、`start_failed`、`recruit`、`operbox`、`depot`、`report_failed` 为可靠帧。满队列收到新帧时，先淘汰最旧的可丢帧；若队内全是可靠帧，关闭慢连接。客户端重连后主动拉取 REST 快照恢复当前状态，服务端不重放历史事件。

core 回调只调用 `EventBus::publish_raw(msg, details_json)` 拷贝并无锁入队。drain 线程用 `bus::EventNormalizer` 将原始消息转换为 `bus::Event`。`app` 将 `TaskRunTracker::observe(type, payload)` 作为观察回调注入归一化器，只有 `task_chain`（除 `extra`）与 `completed` 在扇出前调用它。回调更新运行状态并就地补全负载。返回 `false` 的陈旧事件不广播、不落盘、不通知监听者。扇出依次为广播、落盘、监听者，三路异常分别隔离，归一化成功的事件仍通知监听者一次。

停机时，[EventBus](../../webui/src/bus/event_bus.cpp) 置停机位并等待 drain 线程退出。线程在两次取件之间检查停机位，空闲时每次最多等待 100 ms。从观察到停机请求起，线程用 200 ms 预算按序处理积压事件。每项开始处理前检查预算，耗尽即丢弃余项。已开始的处理会执行完毕，因此 `request_stop_and_drain()` 可能超过 200 ms。

- 所有归一化事件 payload 补 `ts`（daemon 归一化时刻 epoch 毫秒）；`connection`/`async_call` 语义不变。
- `task_chain`：稳定 `action`（`start|completed|error|stopped|extra`）+ `task_chain/task_id/ts`；完成/错误/停止带 tracker 计算的 `duration_ms`，错误带 `error_kind`（core `details.error`），extra 展平 `what/why/params`。空 payload 的 `TaskChainStopped`（core 异常兜底 `{}`）由 tracker 补齐当前链。
- `subtask` 只承载用户可见的日志卡片。[归一化器](../../webui/src/bus/event_normalizer.cpp)按以下规则处理：
  - **负载**：`{ts, task_chain, task_id, kind, level, params, source?, details?}`。前端按稳定的 `kind`（如 `stage_drops`、`recruit_result`）选择文案和渲染方式。
  - **额外信息与错误**：已识别事件使用专用 `kind` 和结构化 `params`。未知 `SubTaskExtraInfo`、`SubTaskError` 分别回退到 `core_event`、`subtask_error`，保留 `details`。
  - **ProcessTask 过滤**：开始和完成只保留选定节点，`SubTaskStopped` 一律过滤。分支探测失败通常无需提示；`UnknownTask` 发 `unknown_task`，其余错误仅在 `Mall` 链顶层 `first` 含 `VisitBegin` 时发 `mall_visit_ignored`（warning）。
  - **SwitchTheme**：按 `taskid` 暂存选中的主题名，链结束时清理。确认、已设置、锁定分别发 `switch_theme_succeeded`、`switch_theme_already_set`、`switch_theme_locked`，均带 `params.theme`。跳过发 `switch_theme_skipped`（空参数），未找到发 `switch_theme_not_found`（带主题名）。
  - **Mall 与 Award** 只识别对应链的 `ProcessTask` 完成事件，保留原有 `subtask` 负载。Mall 的 `StageDrops-Stars-3` / `StageDrops-Stars-Adverse` 发 `credit_fight_completed`（success），`VisitLimited` / `VisitNextBlack` 发 `visit_completed`（info）。Award 的 `Monthly{Green,Yellow,Red}TicketCompleted` 发 `award_monthly_{green,yellow,red}_completed`（success）。凭证不足和黄票余额识别失败发 `award_monthly_{green,yellow,red}_underfunded` 和 `award_monthly_yellow_balance_unrecognized`（warning）。[日志](../../front/src/lib/tasks/subtask-log.ts)复用 WPF 月度兑换译文。告警和整链完成均不写记录。
- `completed`：`AllTasksCompleted` 汇总 `{ts, task_chain, task_id, finished_tasks, duration_ms, chains:[{task_id, task_chain, status, duration_ms, error_kind}]}`；仅在自然完成时发，Stop 路径只有 `task_chain(stopped)`。
- `GET /api/status` 从 `TaskRunTracker` 读取 `current_chain`（空闲为 `null`）和 `active_tasks`。
- `ReportRequest`（30000）→ `NormalizeKind::Internal`，`report.request` 的 `{ts,subtask,url,headers,body}` 仅交给监听者，禁止广播。`events.log` 仅写 `{subtask,url_host}` 摘要，未知子任务名记为 `unknown`；非法上报只留消息编号。
- `report_failed`：每个最终失败的企鹅请求发一次。`host` 是原始目标主机，`attempts` 跨目标累计；有最终状态码时带 `status`，否则 `error="transport_error"`。跳过、队列丢弃、停机取消和一图流失败均不发事件。
- **映射表外 msg**（InternalError/InitFailed/Destroyed…）与**解析失败/非对象 JSON** → 仅落盘 events.log（`unmapped`/`invalid` 留痕），不广播；有意过滤的噪声不落盘。

## REST API

成功默认返回 200，`?` 表示可选字段。依赖 core 的状态、连接、启停与截图端点在装载期间返回 `503 core_not_ready`。未知 `/api` 路由返回 JSON 404。

| 方法/路径 | 请求与成功响应 | 约束与错误 |
| --- | --- | --- |
| `GET /api/status` | `{webui_version, platform, core_mode, core_version, core_loaded, connected, running, starting, run_source, tool_type, current_chain, active_tasks}` | 200 与 503 core_not_ready 均带 `X-MaaWeb-Pid`。判断队列状态需同时检查 starting 和 running。`core_mode` 为 `stub` 或 `native`；空闲时 `current_chain=null`、`active_tasks=[]`。连接页按 daemon 的 `platform`（windows/linux/macos）判断平台能力 |
| `POST /api/connect` | `{adb_path, address, touch_mode?, config?, extras?}` → `202 {call_id}` | 空闲可重连，按 `async_call_id` 关联 WS 结果。400 见连接参数；`409 task_running`、`502 connect_submit_failed` |
| `POST /api/disconnect` | `{disconnected:true}` | 仅已连接且空闲时可断开。`409 task_running`、`409 not_connected`、`502 disconnect_failed` |
| `GET /api/tasks` | `{queue:[{type, enabled, params, name?, gui?}], unknown_entries:[{index, type}]}` | 读取规范化的 `task_queue`，缺席按 `[]`；未在注册表登记的类型原样保留并列入 `unknown_entries` |
| `PUT /api/tasks` | `{queue, source_indices?}` → `{queue, live_indices, unknown_entries}` | 整份替换，未登记类型原样保留（只有显式移除才消失）。`400 invalid_task_queue`、`409 task_structure_locked`；共用错误见下文 |
| `PUT /api/tasks/{index}/params` | `{params:{…}}` → `{index, entry, live}` | 整份替换参数。`400 invalid_task_index`、`400 invalid_task_params`、`404 task_not_found`；共用错误见下文 |
| `GET /api/tasks/types` | `{types:[{type, label_key, runtime_params_supported, fields:[{name, kind, default, required?, values?, min?, max?, runtime_editable}]}]}` | 不含全局派生字段；`fields:[]` 使用原始 JSON 对象编辑器 |
| `POST /api/start` | 可选 `{mode?, index?, fight_stone_once?, recruit_expedite_once?}` → `202 {started:true, skipped_indices?, decisions?}` 或 `202 {started:false, connecting:true, call_id, skipped_indices?, decisions?}`（`decisions` 为 027 决策摘要 `{index, skip, level}`，见[日程内核](#日程内核决策协议与执行记录027)） | `400 invalid_start_request`、`404 task_not_found`、`409 task_running` / `no_enabled_tasks` / `no_runnable_tasks` / `task_structure_locked` / `not_connected` / `connection_not_configured` / `unknown_task_type {index,type}`、`502 connect_submit_failed` / `task_append_failed` / `start_failed` |
| `POST /api/stop` | `202 {stopping:true, cancelled?}` | 异步停止或取消待启动任务。`409 not_running`、`502 stop_failed` |
| `POST /api/shutdown` | `202 {shutting_down:true}` | 可选头 `X-MaaWeb-Expected-Pid` 不匹配时返回 `409 pid_mismatch`，省略时兼容旧客户端。先响应再触发 `ShutdownSignal`，重复请求幂等 |
| `GET /api/screenshot` | 同步刷新，返回 `image/png`，`Cache-Control: no-store` | 运行中可用，慢截图不阻塞状态查询或停止。刷新失败可能返回旧帧或黑帧。`409 not_connected`、`502 screenshot_failed` |
| `GET /api/config` | 原始配置文档，含监听地址与 token | 结构见配置 schema |
| `PUT /api/config` | 整份配置 → `{config, restart_required, warning?, live_indices}` | 先完整校验再断连或改参。重启提示以 daemon 启动时的生效值为准，`warning` 仅提示本次改动且受 CLI 覆盖的字段。400 见错误码目录，另有 `409 client_type_locked` / `task_structure_locked`、`502 disconnect_failed` |
| `GET /api/resources/recruit-tags` | 无参数 → `{available, source, client_type, tags:[{id, client_name, labels}], prefer_tag_ids}` | 无可用词典仍返回 200，`available:false`、`source:"none"`，两个数组均为空 |
| `GET /api/resources/operators` | 无参数 → `{available, source, client_type, operators:[…]}` | 基础资源 `source:"base"`，无有效目录时 200、`available:false`、`source:"none"`、`operators:[]` |
| `GET /api/resources/operators/{id}/avatar` | `image/png`，按 ID 读取本地原图 | ID 非法、目录未收录、头像文件缺失或不可读均为 `404 not_found` |
| `GET /api/resources/items` | `{available,source,client_type,items:[…]}` | 无有效索引返回 200、`available:false`、`source:"none"`、空数组 |
| `GET /api/resources/items/{id}/icon` | `image/png`，鉴权同头像 | 未收录、无效或不可读返回 `404 not_found` |
| `GET /api/resources/stages` | `{now,client_type,server,day_of_week,activity_data,resource_collection,activities,stages:[…]}` | 鉴权沿用 `/api`；资源目录/活动数据缺失或损坏、联网失败均仍返回 200（常驻骨架兜底，活动数据按可用性降级），无新增 5xx |
| `GET /api/resources/infrast-plans` | `{available,resource_dir,plans:[{id,source,filename,label_key,name,title,description,plan_count,plans:[{index,name,description,description_post,period}]}]}` | 无请求参数；内置按文件名升序在前、导入按 id 升序在后。目录缺失或单文件损坏仍返回 200（跳过坏文件并写 daemon 日志）；`resource_dir` 表示内置目录可用，`available` 表示至少一条可返回 |
| `GET /api/resources/infrast-plans/{id}` | `{id,source,filename,document}`，`document` 为已验证的完整方案文档（未知字段保留） | 只接受列表返回的逻辑 ID；未知 ID、内置/导入文件缺失与校验失败统一 `404 not_found` |
| `POST /api/resources/infrast-plans` | `{filename,content}` → `201` 列表项摘要 | 语义对齐 `POST /api/copilot/upload`，`filename` 只做展示与扩展名校验。`400 invalid_json` / `invalid_infrast_request` / `invalid_infrast_filename` / `invalid_infrast_plan {field,reason}`、`413 infrast_plan_too_large`、`500 infrast_plan_write_failed` |
| `POST /api/tools/recruit/start` | 无参数，202 同 `/api/start` | 一次性公招计算，固定不招募、不选标签、不调时间 |
| `POST /api/tools/operbox/start` | 无参数，202 同 `/api/start` | 一次性本地干员识别 `OperBox {}` |
| `GET /api/recruit` | `{available,client_type,core_mode,synced_at,tags,level,result}` | 最近成功的工具箱计算，无快照时数组为空、level 为 0 |
| `GET /api/operbox` | `{available,client_type,core_mode,synced_at,source,own_opers}` | 本地识别 `source:"local"`，无快照时列表为空 |
| `GET /api/depot` | `{available,source,client_type,synced_at,items:{id:数量}}` | 无有效快照返回 200、`available:false`、时间为 null、空对象；core 未就绪 503 |
| `POST /api/tools/depot/start` | 无参数，202 语义和连接、互斥、启动失败码同 `/api/start` | 仅临时执行一次 `Depot {}`，可用 `/api/stop` 取消或停止 |
| `POST /api/copilot/upload` | `{filename,content}` → `201 {filename,stage_name,task_type}` | 上传单份作业，返回受管文件名和默认任务类型 |
| `POST /api/copilot` | `{filename,task_type?}` → 202，响应同 `/api/start` | 一次性执行已上传的作业，停止走 `/api/stop` |
| `GET /api/schedule/preview` | `?mode=all\|once\|from_here&index=N` → `{now, client_type, yj:{day,week,month,day_of_week,next_day_at}, wall:{local_date,local_minute,tz_offset_minutes}, entries:[{index,type,run,skip,level,overrides,note,next_due_at,next_change_at}], all_skipped}` | 只读、不写配置、不触发 core；与 `POST /api/start` 共用同一 evaluate；取关卡、仓库和基建方案快照时不持 `runtime_mutex`；core 未就绪时库存类决策降级为 `fight_inventory_unavailable`。鉴权同 `/api` |
| `WS /ws/events` | 帧格式、负载与背压见上节事件流 | 连接后自行拉取快照 |

### Copilot 单作业

- 两个接口均使用 JSON，遵循 D15。上传的 `filename` 为原始 .json 文件名（支持中文，扩展名大小写不敏感，最多 255 字节，不允许以点开头或包含路径分隔符、控制字符、Windows 非法字符），粘贴可用 `paste.json`。`content` 为 UTF-8 JSON 文本字符串，上传和规范化后各限 1 MiB，JSON 嵌套深度上限 64，HTTP 请求上限 8 MiB。允许执行期间上传。服务端生成独立的 32 位小写十六进制名加 `.json`，原子保存至 `<data>/copilot/`，重启后仍可用，P0 不自动清理。
- 作业要求非空 `stage_name`，常规/悖论要求 `actions` 数组。`type:"SSS"` 按保全结构校验 `tool_men`、`stages` 和分层策略，上传时将缺省的分层 `actions` 补成 `[]` 以兼容 core，使用 `SSSCopilot`。其他作业按 `stage_name` 的 `mem_` 前缀选 `ParadoxCopilot`，其余默认 `Copilot`，可显式切换普通与悖论。未知作业字段保留。地图支持和干员要求等由 core 最终判定。
- 执行只接受上传返回的文件名及可选类型，重新校验文件，仅向 core 提交 `{"filename":"<UTF-8 绝对路径>"}`。复用 Depot 的一次性任务流程、互斥、自动连接、停止和回滚。状态与生命周期事件使用 `run_source:"tool"`，`active_tasks=[]`。不修改持久化队列或其原始参数契约。
- WS `subtask` 将 `CopilotAction` 映射为 `copilot_action`，`params` 保留 `action,target,doc,doc_color,elapsed_time`。文件读取和关卡不支持分别映射为 `copilot_file_read_error`、`copilot_stage_not_supported`。其余事件沿用现有归一化。
- 错误除启动共用码外包括 400 `invalid_json`（请求 JSON）、`invalid_copilot_request`、`invalid_copilot_filename`、`invalid_copilot_content {field,reason}`、`invalid_copilot_task_type`，404 `copilot_not_found`，413 `copilot_too_large`，500 `copilot_read_failed`、`copilot_write_failed`。字段位置用 JSON Pointer，根为 `""`。`reason` 为 `invalid_json`、`expected_object`、`too_deep` 或 `invalid_field`。

### 状态与启停

- **状态**：按 `running`、`starting`、`connected` 的顺序判断运行、自动连接启动、已连接，否则为空闲。`active_tasks` 仅在运行中列出本轮已追加条目 `{index, type, task_id, status, stone_once?, expedite_once?}`。仅临时启用源石的 Fight 带 `stone_once:true`；仅一次性启用加急许可的 Recruit 带 `expedite_once:true`。`index` 是配置队列原下标，`status` 为 `pending`、`running`、`completed`、`error` 或 `stopped`。
- **选区**：无请求体或缺省 `mode` 按 `all` 运行全部启用项。`once` 只运行 `index` 指定项，忽略 `enabled`；`from_here` 从该项起运行启用项。后两者须提供非负整数下标。连接前校验队列和选区，拒绝越界或无可运行项，选区不写回配置。Fight 预检读取资源后复核客户端、队列和连接配置，期间发生变化则返回 `409 task_structure_locked`。部分跳过时响应附 `skipped_indices` 原下标数组。
- **决策协议（[027](027-schedule-kernel.md)）**：启动预检按条目产出 `{skip, level, overrides, locked, next_due_at, next_change_at, note}`。`skip` 非空的条目不追加并计入 `skipped_indices`；Mall / Award 等**参数门控**条目仍追加，但 `overrides` 改写 params，且被门控的 params 键必须进入 `locked`（运行中热更新复核，拒绝回退到未门控值）。全部跳过仍返回 `409 no_runnable_tasks`。
- **自动连接**：未连接时按保存的 `connection` 提交连接，`StartCoordinator` 保存队列和选区快照。`starting=true` 期间，连接、断开、再次启动、`PUT /api/tasks*` 和改变队列的 `PUT /api/config` 均返回 `409 task_running`。连接成功后启动快照；连接或启动失败时清除 `starting`，通过 WS `start_failed` 通知。
- **执行**：直接启动与自动连接成功后都在 `runtime_mutex` 内清空残留任务，按原下标顺序追加并启动。追加或启动失败时用 `clear_tasks` 回滚整轮。任务异步执行。
- **停止**：自动连接期间仅取消后续启动，返回 `cancelled:true`，已提交的连接仍可能完成。运行中受理停止后 `running` 可能暂时为真；手动停止保留连接，当前链发 `task_chain(stopped)`，不发 `completed`。

### 连接参数

`POST /api/connect` 的请求体与 `POST /api/start` 自动连接读取的 `connection` 块共用以下规则。手动连接字段非法返回 `400` 和下列错误码；自动连接遇到缺失或无效的配置返回 `409 connection_not_configured`。解析不改写已保存的配置。

- `adb_path`、`address` 必须是去除首尾空白后非空的字符串，否则返回 `missing_field`。提交前检查 daemon 上的 adb 文件可执行（裸命令查 PATH），失败返回 `invalid_adb_path`。MaaFw + MaaLinuxControlUnit 不调用 adb，允许非空占位值。
- `touch_mode`、`config` 去除首尾空白后透传 core；缺席或空串分别使用 `minitouch`、`General`。非字符串（含 `null`）分别返回 `invalid_touch_mode`、`invalid_config`。core 拒绝触控模式也返回 `invalid_touch_mode`。
- `extras` 缺席、`null` 或 `{}` 时跳过。仅非空对象在设置实例选项之后、`async_connect` 之前传给 `AsstSetConnectionExtras(name, extras)`。其他类型或适配器拒绝时返回 `invalid_extras`。
  - [`extras_name`](../../webui/src/tasks/connect_request.cpp) 先检查 `touch_mode`。若为 `MaaFw`，无论 `config` 如何都用 `MaaFw`。否则，`config` 为 `MuMuEmulator12`、`LDPlayer`、`ModAVD`、`WSA`、`WSAOld`、`ARPS` 时用 `config`，其余用 `touch_mode`。
  - 按最终的 `name` 补齐字段。`ModAVD` 兼容 `root_path` → `root`，`MuMuEmulator12` 兼容 `emulator_path` → `path`，后者在 `touch_mode` 为 `MumuExtras` 时还补 `touch: true`。显式 core 键优先。
- 忽略请求体中的 `client_type`，两条路径均从配置读取全局客户端类型，旧配置回退规则见下方配置 schema。

### 队列与运行中改参

- **任务描述符**：20 个发布类型（含 `VideoRecognition`，不含 `Debug`）的字段、类型、默认值和枚举以 [task_registry.cpp](../../webui/src/tasks/task_registry.cpp) 的 `describe_task_types` 为准。`runtime_params_supported` 和 `runtime_editable` 仅供参考，热更新最终由 core 决定。[param-layout.ts](../../front/src/lib/tasks/param-layout.ts) 定义分组、联动、提示和主题相关选项。
- **规范化**：条目只允许 `type`、`enabled`（默认 `true`）、`params`（默认 `{}`）、`name`（字符串，移除换行并去首尾空白，空名省略）、`gui`（可选对象，见下）。允许空队列与重复类型，顺序不变；仅前端限制 `StartUp` 至多一个。`SwitchTheme.themes` 缺省补 `[]`，空列表由 core 跳过并发 `SwitchThemeSkipped`。
- **参数**：未知参数透传。校验时清除 `StartUp`、`CloseDown`、`Fight` 的 `client_type` 和 `Fight`、`Recruit` 的 `server`，追加或热更新前按全局客户端类型注入。队列校验与下发携带 `TaskContext{client_type, pc_connection}`（来自全局 `game.client_type` 与 `connection.config == "PC"`）：StartUp 的 `account_name` 去除首尾空白，PC 连接或客户端不属于 `Official/Bilibili/txwy/YoStarKR` 时清空，PC 连接强制 `start_game_enabled=false`；`params` 内的 `AccountSwitchEnabled`、`account_switch_enabled`、`gui` 在规范化时移除。
- **校验错误**：队列或条目非法分别返回 `invalid_task_queue`、`invalid_task_entry`。请求数据有误为 400，读取已保存队列发现错误为 500。
- **未登记的任务类型**（[026 P1.7](archive/026-task-form-gap-audit-closed.md#p17-未知任务类型导致整个队列页加载失败)）：`UserDataUpdate` / `DepotMaintain` 等 WPF 侧任务不在注册表内。读取已存队列（`GET /api/tasks`）、`PUT /api/tasks` 与 `PUT /api/config` 一律**原样保留**（仍做条目结构校验：`type` 非空字符串、`enabled` 布尔、`params` 对象、`name` 字符串、`gui` 对象；缺省 `enabled` 和 `params` 时分别补 `true` 和 `{}`，不做类型级参数校验，`name` 不规范化）。`GET /api/tasks` 和 `PUT /api/tasks` 在响应 `unknown_entries:[{index,type}]` 中上报；只有客户端显式移除才会从配置消失。单项 `PUT /api/tasks/{index}/params` 保持严格（`400 invalid_task_entry {field:type, reason:unknown_type}`）。`POST /api/start` 选区内含未登记类型时拒绝启动（`409 unknown_task_type {index,type}`），未选中或已禁用的未知条目不阻塞。前端在队列页展示「不支持」徽标与提示，提供逐条/全部移除入口，不提供参数编辑。
- **热更新**时，整份替换队列或配置须保持长度和各项 `type`、`enabled`、`name` 不变（缺席 `task_queue` 按空队列）。批量请求只下发参数有变化的条目，单项请求直接替换指定参数。仅启用且有 `pending` 或 `running` 映射的条目调用 `AsstSetTaskParams`，以 `live_indices` 或 `live:true` 标识。`once` 选中的禁用项也有活动映射，改参须通过本轮锁定检查，通过后仅保存。
- **失败处理**：写入队列、单项参数或整份配置时均先下发再保存。core 拒绝时停止下发且不写盘（`409 task_params_rejected`）；保存失败保留原配置（`500 config_write_failed`）。两种情况都按逆序用原任务 ID 和含派生字段的旧参数恢复已受理项。单项恢复失败只记日志，继续恢复其余项，保留原 HTTP 错误。
- **基建方案参数**：`Infrast.filename` 保存逻辑 ID 而非绝对路径，写入、启动预检与下发时的解析规则见[基建方案目录与导入](#基建方案目录与导入)。

### 任务级 GUI 状态与自动公招

- `task_queue[].gui` 与顶层 `gui` 独立。整队/整份配置保存和回读包含它，单项 `PUT /api/tasks/{index}/params` 只替换参数。`gui` 的未知字段保留；空对象省略。除 Infrast 周排班、自动选班输入和下节列出的 Fight 启动时锁定项外，允许运行中修改。单独改变 `gui` 不触发整队热更新。追加、热更新及回滚只使用 `params` 加派生字段。复制任务时深拷贝公招和理智作战偏好，临时碎石与加急许可的一次性开关不复制，删除、排序随条目处理。
- StartUp 的 `gui.startup.account_switch_enabled` 控制是否下发账号名（对齐 WPF `AccountSwitchEnabled`，不发送 core）；缺失时按 `account_name` 非空迁移为开启。开关关闭或 PC/不支持客户端时下发前移除 `account_name`，但配置仍保留用户输入以免切换客户端丢失。
- Recruit 的 `gui.recruit` 只在开关关闭时缓存原值：`disabled_first_tags`、`disabled_preserve_tags` 为字符串数组（含空数组），`disabled_level3_recruitment_permit_reserve` 为 1–999 整数。对应 `params` 写 `[]`、`[]`、`0`。开启后恢复值并删除对应缓存。手动写入非空数组或正数优先，规范化时清除冲突缓存。`preserve_tags` 缺席时才解释旧 `skip_robot:true` 为保留「支援机械」。
- [Infrast 基建换班](archive/011-taskqueue-parity-completed.md#p22-infrast-基建换班) 的可选对象 `gui.infrast` 由 [`normalize_infrast_gui`](../../webui/src/tasks/infrast.cpp) 校验，所有字段均可缺省。
  - `use_weekly_schedule` 和 `plan_auto` 为布尔值。`weekly_schedule` 与 Fight 共用 [ISO 星期校验](../../webui/include/schedule/rule.h)，只接受 1–7 的整数数组。缺省表示全选，空数组表示全不选，关闭周排班时仍校验并保留已选星期。
  - `rooms` 为有序数组，每项含非空字符串 `room` 和布尔值 `enabled`。房间名不得重复，须覆盖[前端房间表](../../front/src/lib/tasks/infrast-params.ts)的 11 个已知房间，允许额外设施。结构错误按 `gui.infrast.rooms` 报错。若启用项的名称或顺序与 `params.facility` 不一致，保留 `facility` 并清除 `rooms`，前端按参数重建。单项改参也遵循此规则。`facility` 仍只校验为字符串数组，core 常规模式只看启用集合，自定义与轮换模式按顺序执行。
  - 开启周排班后，常规、轮换、自定义模式均按客户端游戏历星期判断。整队、单次、从此处启动以及预览先判断排班，仅对本次执行的条目解析方案文件。启动时跳过整条任务会发布 `info` 级 `subtask`，`kind` 为 `infrast_skipped_weekly_schedule`，`params.index` 保留原下标。运行中修改活动条目的排班开关或星期数组返回 `409 task_params_rejected`。
  - 自定义模式下，`plan_auto: true` 由 [daemon](../../webui/src/tasks/infrast.cpp) 按本机墙钟分钟匹配 `plans[].period`。起止分钟均含在内，重叠时按文件顺序取首个命中。若无时段或全部未命中，仍执行首项，启动时发布 `warning` 级 `infrast_plan_fallback`，含原队列下标。预览只返回决策。
  - 自动选班时忽略已有的整数 `params.plan_index`，只在本轮 `overrides.plan_index` 中记录所选下标。运行中锁定自动选班状态、方案文件及原下标（含缺省），热更新和回滚沿用启动时的选择。手动模式（`plan_auto` 缺省或为假）仍校验下标范围，缺省下标为 0。
- Mall 的 `gui.mall` 与 Award 的 `gui.award` 均为可选对象。[队列校验](../../webui/src/tasks/task_queue.cpp)只检查本任务的已知开关，要求布尔值。空段省略，未知字段透传，读取偏好时才应用默认值。
  - Mall 的 `credit_fight_once_a_day` 默认 `true`，`visit_friends_once_a_day` 默认 `false`。
  - Award 的 `green_ticket_store`、`yellow_ticket_store`、`red_ticket_store` 默认关闭。绿票的 `green_ticket_floor1`、`green_ticket_floor2_headhunting_permit`、`green_ticket_floor2_recruitment_permit` 和黄票的 `yellow_ticket_headhunting_permit`、`yellow_ticket_module_data_block` 默认开启。关闭商店或第一层仍保留子项偏好。红票没有独立子项。
  - [参数描述符](../../webui/src/tasks/task_registry.cpp)中的五个同名购买键与 `red_ticket_module_data_block` 均为可选布尔值，core 默认 `false`，`runtime_editable=false`。规范化会移除误填到 `params` 的 `gui`、`records`、每日开关、商店总开关和对应 WPF 时间字段。[启动与预览](../../webui/src/tasks/record_gates.cpp)按 GUI 商店开关、购买偏好和本月完成记录派生六个购买参数。绿票第二层要求第一层开启，直接填写 `params` 不能开启商店。修改绿票或黄票的购买子项只清除对应商店记录，切换总开关保留记录。
  - Mall 为启用每日限制且已完成的子项下发 `false`。两类任务的其它参数照常执行，`skip` 为空。`locked.params` 保存被门控的原始布尔值，`null` 表示缺省。运行中热更新与回滚沿用本轮门控，改动锁定参数或新增底层兑换参数返回 `409 task_params_rejected`。
- `Recruit.select`、`confirm` 必填、允许空数字数组；`times` 为非负整数；`recruitment_time` 的 `"3"` 至 `"6"` 键如存在必须是整数分钟。新建任务的 WPF 初值由前端设置，旧条目不补写。误填到 Recruit `params` 的 `gui`、`PreferTagEnabled`、`PreserveTagEnabled`、`Level3RecruitmentPermitReserveEnabled` 在规范化时移除。`params.expedite` 仅本轮有效、不落盘，规范化时移除（旧配置持久化值不生效）；`POST /api/start` 可带 `recruit_expedite_once:[{index,entry}]`，仅接受本次选区内匹配已保存条目快照的 Recruit，追加时注入 `expedite:true`，自动连接沿用启动时的选区快照，运行中热更新与回滚继续携带本轮值，取消或失败后需重新勾选。序列化对账见 [011 P2.1](archive/011-taskqueue-parity-completed.md#p21-recruit-自动公招)。

### 理智作战（011 P2.3）

- 可选 `gui.fight` 保留未知字段。`params.stage` 是主关，存在非空字符串数组 `stage_plan` 时与首项同步，冲突时以 params 为准。单项替换 params 时省略 stage 会清空候选首项。`use_optional_stage` 关闭时只执行首项。`is_stage_manually` 保留资源关编号，否则迁移 CE-6、LS-6、CA-5、AP-5、SK-5。支持 `hide_unavailable_stage`、`stage_reset_mode`（默认 ignore，可选 current）、`use_custom_annihilation` / `annihilation_stage`、`use_weekly_schedule` / `weekly_schedule`（ISO 1–7，默认全选）和 `hide_series`。
- `disabled_medicine/stone/times/medicine_expire_days` 分别缓存关闭时数值，`disabled_drop` 缓存关闭的单材料。普通模式写 `params.drops`，非空时优先于 `inventory_target:{id,count}`。每轮按同客户端、同 core 模式的仓库快照换算缺口，不累计同轮掉落。`use_expire_medicine_for_activity` 在第一个进行中活动剩余不足 48h 时取 8 减鹰历星期，与普通临期药天数取最大值。
- `allow_use_stone_save` 由用户确认后启用，已有正数 stone 的旧配置继续有效。新表单启用碎石强制药量 999，持久启用时用 `before_stone_medicine` 暂存原值，关闭后恢复。`POST /api/start` 可带 `fight_stone_once:[{index,count,entry}]`，仅接受本次选区内匹配已保存条目快照的 Fight，数量 1–999。一次性覆盖仅存于本轮，自动连接沿用启动时准备的同一快照。
- 三种启动入口均按周计划、首个开放关和库存判断，空关卡为当前/上次。过期活动默认跳过，current 仅对已确认过期的下拉关卡回退。跳过产生 `subtask` 日志，kind 为 `fight_skipped_weekly_schedule`、`fight_skipped_no_open_stage`、`fight_inventory_unavailable` 或 `fight_inventory_enough`，params 含原 index。全部跳过返回 409 no_runnable_tasks。队列 task_chain 可附原 index，跳过项不参与运行映射和汇总。运行中锁定选关、排班、活动临期药开关、库存目标与单次碎石，热更新与回滚复用本轮派生值。

### 日程内核、决策协议与执行记录（027）

统一处理"按时间轮换"任务的薄内核，计划见 [027](027-schedule-kernel.md)，决策见 [000](000-overview.md) D27 / D27a–D27f。[游戏历与墙钟](../../webui/include/schedule/game_calendar.h)、[决策协议](../../webui/include/tasks/entry_decision.h)、Fight 策略、Infrast 周排班与方案时段、只读预览接口与启动响应中的 `decisions` 摘要已实现。Mall 和 Award 已按完成事件写回记录，并在预览和启动时应用门控。

- **时间基准**：游戏历（客户端固定时区偏移 + 每日 04:00 换日）用于周排班、每日 / 每月 / 每周记录与关卡 `open_days`；**daemon 本机墙钟仅用于 Infrast 自定义方案时段**（含 DST，按分钟比较，不做时区归一）；活动窗口与资源收集是 `StageActivitySource` 解析出的 epoch ms，不是时钟。每次评估实时计算，不缓存星期（不照搬上游惰性 `CurDayOfWeek`）。
- **模块**：`webui/src/schedule/`（`game_calendar` / `rule` / `records` / `preview`）是只依赖 `util` 与 nlohmann 的叶子模块，`resources/stage_catalog` 保留 `resources::yj_day_*` 兼容别名；`tasks/entry_decision` 按 type 分派各任务策略，`tasks/record_writer` 负责事件写回。
- **决策协议**：`{skip, level, overrides, locked, next_due_at, next_change_at, note}`，语义见[状态与启停](#状态与启停)。[评估函数](../../webui/src/tasks/entry_decision.cpp)按选区原下标生成决策。直接启动、自动连接后启动、运行中热更新和回滚复用同一轮的决策快照。
- **各任务规则**：Fight 迁入（行为与 kind 不变）；Infrast 周排班整条 skip、方案时段按本机墙钟选 `plan_index`；Mall 每日一次与 Award 月度兑换是**参数门控**（`credit_fight` / `visit_friends` 与 6 个凭证商店 core 键），任务本身仍追加。
- **执行记录**存于 `gui.<task>.records.<name>`。Mall 的 `credit_fight` / `visit_friends` 使用 `yj_day`，Award 的 `green` / `yellow` / `red` 使用 `yj_month`，周记录预留 `iso_week`。每条记录还有 `client_type` 和非负整数 `at_ms`（Unix 毫秒，仅供审计）。[到期判断](../../webui/src/schedule/records.cpp)比较游戏历键，记录缺失、非法或客户端不匹配均视为未完成。
- **daemon 独占写**。[ConfigStore](../../webui/src/config/config_store.cpp) 在锁内用最新记录覆盖 `PUT /api/tasks` 与 `PUT /api/config` 中的记录，默认按下标和任务类型对应。请求省略记录也保留本地值。单条改参同样合并最新记录。响应返回这次实际提交的内容。
- **复制、重排与导入**。[队列页](../../front/src/lib/api/tasks.svelte.ts)在插入、删除或重排时额外提交 `source_indices`，与新队列等长。原条目给出保存前的下标，必须互异、未越界且类型一致。新增和复制项填 `null`，清空记录。非法映射返回 `400 invalid_task_queue`，运行中提交映射返回 `409 task_structure_locked`。该字段不落盘。独立的 [`ConfigUpdate::apply_import`](../../webui/src/tasks/queue_control.cpp) 对导入配置执行相同校验，清空外部和本地记录。配置导入页面仍归 [018](018-global-settings-parity.md)。
- **写回**。[RecordWriter](../../webui/src/tasks/record_writer.cpp) 在总线启动前独立于 libcurl 注册。drain 线程按 `task_id` 和链名向 [TaskRunTracker](../../webui/src/tasks/task_run_tracker.cpp) 查询当前非工具轮次的运行中条目，只入槽，不读配置或持有 `runtime_mutex`。独立 `jthread` 取走批次并释放槽锁，按事件 `ts` 和本轮客户端生成游戏历键，同一条目的不同记录合并提交。Mall 实际完成就记录，每日一次开关只影响门控。
- **迟到事件**。启动快照包含进程内的条目标识和绿票、黄票购买目标版本。标识随 `source_indices` 转移，复制、新建和导入重新分配，均不写入 JSON。运行中允许修改下轮商店偏好，修改购买子项只清除对应商店的记录并递增其版本。单独切换总开关保留记录。[ConfigStore::apply_task_records](../../webui/src/config/config_store.cpp) 在配置锁内定位原条目，排除已删除条目、旧目标和不匹配的客户端，按记录名部分合并，原子写盘并滚动备份，成功才更新内存。
- **启动与停机**。预览和启动在读取配置快照前调用 `flush()`，等候调用时已接收的批次完成。失败写入记日志并唤醒等待者，后续批次继续处理。自动连接沿用本轮决策和标识。停机先排空事件总线，再销毁写回器并等待已接收的请求处理完毕，最后重置跟踪器。Stub 与 Native 共用同一配置下的记录，测试使用独立 `--config`。
- **预览**：`GET /api/schedule/preview` 与启动共用同一 evaluate，只读、不写配置、不触发 core。`next_due_at` 语义：周排班为下一命中游戏日 04:00，Mall 为下一游戏日 04:00，Award 为下一游戏月首日 04:00。自动选班的 `note` 给出计划名和命中时段，回落时只给首项名称。`next_change_at` 为严格晚于当前时刻的下一时段起点（Unix 毫秒），没有时段时为 `null`。
- **配置**：`gui.infrast` / `gui.mall` / `gui.award` 全部可选，`version` 保持 1（D27d）；`validate_task_entry` 的 gui 分支新增三类归一化，`gui` 未知键继续透传。
- **不在本轮**：定时触发器与强制启动（[011](011-taskqueue-parity.md) P3.2）、`UserDataUpdate` / `DepotMaintain`、运行时长限制（[018](018-global-settings-parity.md) G2）、Infrast 完成后自动轮换。

### 公招 Tag 词典

- **来源**：在探测到的 `<core_dir>/resource/` 下，`Official`、`Bilibili` 取 `recruitment.json`（`base`），其余客户端取 `global/<client_type>/resource/recruitment.json`（`global`）。`--skip-core` 命中目录时也可读取。只解析 `tags`，不要求 `operators`；保留键与字符串值均非空的条目，按键排序。
- **存值**：`preserve_tags` 存中文 `id`，`first_tags` 存客户端词条 `client_name`。`prefer_tag_ids` 按 WPF 的 16 个倾向候选顺序保留可用 ID。Native 当前只加载基础资源，外服 `first_tags` 匹配仍依赖 [global 资源叠加](003-backlog.md)。
- **显示**：`labels` 是 `zh-cn`、`zh-tw`、`en-us`、`ja-jp`、`ko-kr` 多语言表，浏览器按界面语言取值，无需传 `lang`。某语言缺词或文件损坏时相应标签回退到 `client_name`。仅当前客户端文件不可用或没有有效词条时，整个词典降级。
- **缓存**：[RecruitTagCatalog](../../webui/src/resources/recruit_tag_catalog.cpp) 按客户端类型缓存内存快照。每次请求读取当前 `game.client_type` 并检查五份文件的存在性、大小和修改时间，文件指纹变化时重建。

### 干员目录与头像

- 读取 `<core_dir>/resource/battle_data.json` 的 `chars`。按 MaaWpfGui `DataHelper.Operators` 保留八种干员职业，排除虚拟干员；只接收合法 `char_` ID、非空中文名和 1–6 星。按 `sort_index`、`id` 升序。探测命中即可用，含 `--skip-core`，不要求连接设备。
- 每项 `{id, canonical_id, name, client_name, labels, rarity, profession, sub_profession, position, sort_index, available_in_client, has_avatar}`。`id` 区分同名形态；近卫、医疗阿米娅的 `canonical_id` 指向 `char_002_amiya`，其余等于 `id`。`profession`、`sub_profession`、`position` 使用原始代号。中文 `name` 与五语言 `labels` 均来自基础文件，缺译回退中文。`client_name` 取当前游戏客户端语言，外服可用性按 `name_*_unavailable` 判定；未实装条目保留。不同任务的额外候选限制由各自功能处理。
- `OperatorCatalog` 在客户端类型、文件存在性、大小或修改时间变化时重建目录，按头像目录修改时间更新 `has_avatar`（普通文件存在，不保证能解码）。头像仅从 `template/avatar/{id}.png` 按需读取，拒绝头像文件符号链接、超过 4 MiB 或 PNG 签名无效的文件（404）；两条路由共用 API 鉴权。浏览器通过 `apiFetchBlob` 带 Bearer 获取，缺失或解码失败显示占位。

### 工具箱一次性任务与识别结果

- `GET /api/status` 的 `run_source` 为 `queue`、`tool` 或空闲时 null，涵盖自动连接阶段。工具运行期间 `active_tasks=[]`，不占用队列下标或热更新映射。队列页仅同步忙闲状态，保留队列进度和汇总。
- 工具的 WS `task_chain` 生命周期事件（`start`、`completed`、`error`、`stopped`）和整轮 `completed` 由 `TaskRunTracker` 补上 `run_source:"tool"`。`start_failed` 由 `StartCoordinator` 标明同一来源。[归一化器](../../webui/src/bus/event_normalizer.cpp) 将 `TaskChainExtraInfo` 直接转成 `task_chain`（`action:"extra"`），跳过观察回调，不带顶层 `run_source`，也不改变运行状态。
- `tool_type` 在工具自动连接及运行期间为 core 任务类型（含 Copilot 各变体），其他时候为 null。工具的 `start_failed` 也携带 `tool_type`。识别、Copilot 与队列共用 `runtime_mutex`、自动连接、追加与启动回滚、`POST /api/stop`。运行或等待连接期间再次启动返回 `409 task_running`。识别参数由 daemon 构造，不读取队列草稿。
- 公招仅使用工具链 `Recruit`，参数固定为 `{"select":[],"confirm":[-1],"times":0,"set_time":false,"refresh":false,"expedite":false}`，另按全局客户端注入 `server`。MaaCore v6.24.0-beta.2 的 `AutoRecruitTask::is_calc_only_task` 依赖 `confirm` 中的 -1。读取 `RecruitTagsDetected` 和 `RecruitResult` 的归一化 `params`，保留全部标签、保底星级及有序 `result:[{tags,level,opers:[{id,name,level}]}]`，存入 `data/recruit/<client>.json`。队列公招仅保留日志。
- 队列与工具的 `OperBox` 和 `Depot` 均更新各自快照。`OperBoxInfo` 每次翻页返回累计列表，归一化为内部 `operbox.info`，舍弃 `all_opers`，只记录时间、任务 ID 和数量。取 `done:true` 的完整拥有列表，写入 `data/operbox/<client>/OperBoxData.json`，结构为 `{done:true,source:"local",syncTime,own_opers:[{id,name,own,elite,level,potential,rarity}]}`。保留形态 ID，本地识别不填充技能和模组。GET 将 `syncTime` 映射为 `synced_at`。
- `RecognitionStore` 后台线程按链名和任务 ID 关联回调，按开链时的客户端和 core 模式隔离，同客户端账号共享。Stub 在类型目录下增加 `stub/`。只有有效结果与链成功同时满足才原子替换，失败、取消与停止保留旧文件。GET 读最近成功快照，时间为 UTC ISO 8601。文件缺失或无效返回 200、`available:false`、`synced_at:null`，core 未就绪返回 503。
- `recruit`、`operbox` 与 `depot` 可靠帧均含 `{task_id,client_type,state,count,code?}`。状态为 `progress|saved|failed|stopped`，数量分别统计组合、拥有干员、物品种类。错误码为事件名加 `_empty`、`_failed` 或 `_write_failed`，仓库另有模板错误。链结束时写盘可能尚未完成，前端在 `saved` 后重新读取快照。

### 物品目录与仓库库存

- `ItemCatalog` 合并基础与四份 `global/<client>/resource/item_index.json`，`source` 优先 `base`，仅外服可用时为 `global`。按 `sort_id,id` 排序，保留所有分类。每项 `{id,name,labels,client_name,available_in_client,classify_type,rarity,sort_id,formula,has_icon,drop_candidate}`。名称缺译回退中文或首个有效译名，客户端可用性按实际索引判断；`rarity` 为原值或 null，`formula` 为合成原料 ID 到数量映射。`drop_candidate` 对齐 WPF Fight 的十进制 ID 和排除清单。索引与图标缓存失效、PNG 限制同干员；按 ID 读取 `template/items/{id}.png`，浏览器将纯黑转透明。
- 以 Depot 链启动时的客户端与 core 模式隔离库存。同一客户端的账号共用快照。`DepotInfo.details.data` 支持 JSON 字符串和对象，按 task_id 关联，只有 `done:true` 且链成功才由后台线程原子替换 `data/depot/<client>.json`（Stub 在 `data/depot/stub/`）。模板错误、停止、空结果、写盘失败均保留旧快照。`synced_at` 为 UTC ISO 8601，`source` 为 `stub` 或 `native`。有效快照缺项按 0，无快照为未知。暂不累加作战掉落。
- WS `depot` 帧携带 `task_id,client_type,state,count`，状态为 `progress`、`saved`、`failed` 或 `stopped`，失败另带 `code`（`depot_template_error`、`depot_empty`、`depot_failed`、`depot_write_failed`）。前端收到 `saved` 或重连后重新读取库存。工具箱与 Debug 按需加载同一库存，目录与快照仅在客户端一致时关联。

### 关卡目录与活动数据

- `GET /api/resources/stages` 由 [StageCatalog](../../webui/src/resources/stage_catalog.cpp) 提供，无请求参数。顶层返回 `{now, client_type, server, day_of_week, activity_data, resource_collection, activities, stages}`：时间为 epoch ms；`server` 由全局 `game.client_type` 派生（`Official/Bilibili→CN`、`txwy→ZH_TW`、`YoStarEN→US`、`YoStarJP→JP`、`YoStarKR→KR`）；`day_of_week` 为 ISO 1–7（1=Mon），按对应服务器时区（UTC+8 / UTC-7 / UTC+9）每日 04:00 鹰历换日计算。
- **活动数据源与出站约束**：[StageActivitySource](../../webui/src/resources/activity_source.cpp) 在 `<data_dir>/cache/gui/` 缓存并拉取 `StageActivityV2.json`：主 `https://api.maa.plus/MaaAssistantArknights/api/gui/StageActivityV2.json`，备 `https://api2.maa.plus/MaaAssistantArknights/api/gui/StageActivityV2.json`。只拉取活动时效 JSON，不属于资源包下载/解压更新器。出站直接同步调用 `net::HttpTransport`（生产为 `CurlHttpClient`），**不进 `HttpQueue`**，不依赖 `http` 入站模块；TLS 证书/主机名验证开启、默认环境代理、不跟随重定向、响应体上限 1 MiB（`body_truncated` 拒绝）。libcurl 不可用时传空 transport，仅读本地缓存、禁用联网刷新且不拒启 daemon。
- **缓存文件与 ETag**：正文落盘于 `<data_dir>/cache/gui/StageActivityV2.json`（原始响应字节 tmp+rename 原子替换，保留分组顺序、POSIX 0600、无 `.bak`），与 WPF 主缓存路径一致，兼容手工拷入；主备共享一份正文，不另建 `.api2`。sidecar `<data_dir>/cache/gui/StageActivityV2.meta.json` 保存 `{fetched_at, body_size, hash, source_url, etag}`，只为当前正文保留提供它的 URL 与 ETag（200 无标签则清空）；仅当 `body_size` 与 FNV-1a 64 hash 同当前正文匹配时才采信 sidecar 的 `fetched_at` 与显式关联标签，否则忽略旧 ETag 且 `fetched_at` 回落文件 mtime。旧格式 `etags` 表无法证明标签归属，保留正文但舍弃标签。因此 ETag 不跨主备串用，也不会覆盖 WPF 全局 `cache/etag.json`。
- **条件请求**只向当前正文的来源 URL 发送带关联 ETag 的 `If-None-Match`。
  - 304 仅在本次请求带有该条件头且当前正文、来源和标签仍匹配时有效。此时更新 `fetched_at`，采纳响应中的非空 ETag，保留正文并将 `source` 设为 `"cache"`。遇到孤立 304 时，在剩余预算内对同一 URL 补发一次无条件 GET。
  - 200 仅在传输成功、正文非空且未截断、JSON 根为对象且至少含一个已知客户端对象分节时替换缓存。新正文只关联此次响应的 URL 和 ETag，未返回标签则清空旧标签。写盘失败仍使用内存中的新正文。200 和 304 都只在对应正文已落盘时写入 sidecar。
- **刷新策略**由 [`StageActivitySource`](../../webui/include/resources/activity_source.h) 统一管理。`StageCatalog` 在 `stages.json` 锁外调用 `get()`，首拉期间不占用本地元数据锁。
  - 内存文档（`shared_ptr<const StageActivityDocument>`）保留五个客户端中所有可用分节。`Bilibili` 查 `Official` 分节，其余按客户端名查询。切换 `game.client_type` 后下一次读取即可切换分节。
  - 无有效缓存时，首次 `get()` 同步拉取一次，主备请求和重试共享 `initial_sync_budget`（默认 4 秒）。只有首拉期间仍缺正文的并发读者才会等待。每次 `wait_for` 最多等 `initial_sync_budget + 500 ms`，超时后循环复核，可能再次等待。
  - 有正文时立即返回当前视图。距 `fetched_at` 达到 12 小时或跨过当前客户端的鹰历 04:00 日界时，标记 `stale:true` 并请求后台刷新。后台每次请求的连接超时为 2 秒，总超时为 5 秒。后台刷新期间 `get()` 不等待，无正文也立即返回 `available:false`。
  - 整轮刷新失败后冷却 60 秒。冷却期间 `get()` 直接返回当前视图，不排队，也不预约到期刷新。冷却结束后，下一次 `get()` 发现正文缺失或过期时才触发补拉。
  - 测试和工具可通过 `refresh_once()` 跳过冷却主动刷新。首拉、后台刷新与主动刷新同一时刻最多执行一轮。已有刷新在途时，`refresh_once()` 等待其结束或收到停机请求。
- **停机**时，`DaemonApp` 先调用 `http_server->stop()`，再调用 `activity_source->stop()`，之后才停 core、限时排空总线。`send`、后台 worker 的等待和 `refresh_once()` 的等待共用同一停止令牌。`get()` 的定时等待未传停止令牌，靠 `stopping` 标志和条件变量通知退出。`stop()` 设置标志、请求取消并唤醒所有等待者，随后等待后台 worker 退出。`stage_catalog` 先于 `activity_source` 析构。
- **活动数据解析**
  - 活动 `Tip/StageName` 为 API 原文（随数据分节语言），daemon 不翻译；`UtcStartTime/UtcExpireTime` 严格按 `yyyy/MM/dd HH:mm:ss`（合法日历日期、精确 19 字符）与 `TimeZone` 整数小时偏移（`-14..14`）换算 epoch ms。活动窗口状态为 `now <= start → upcoming`、`start < now < expire → open`、`now >= expire → expired`。`resourceCollection` 非法仅置空该节；分组时间非法跳过该组并告警，其余组保留；兼容 WPF `activity/stages/minimumRequired` 小写别名。
  - `activity_data` 包含 `{available, source, fetched_at, stale}`。成功的网络 200 返回 `source:"network"`，读盘、304 验证成功或刷新失败后沿用旧正文时返回 `"cache"`。无有效数据时返回 `available:false, source:"none", fetched_at:null, stale:false`。`fetched_at` 取最近一次成功 200/304 的时间，手工缓存未校验前取匹配的 sidecar 时间或文件 mtime。成功刷新后 `stale` 恢复为 `false`。
- **`resource_collection` 与 `activities`**：`resource_collection` 无有效项时为 `null`，否则 `{tip, start_at, expire_at, status}`；`activities` 按 API 原分组顺序包含所有有效分组（含未开始与已过期），每项 `{id, stage_name, tip, start_at, expire_at, status}`。解析用 `ordered_json` 后存入有序 `vector`，不丢原 key 顺序。
- `stages` 返回 19 个常驻骨架项（顺序 `main → resource → chip → annihilation`，末尾为 `hidden:true` 的常驻活动关 `OF-1`/`OF-F3`）后追加 SideStory 活动关，项结构为 `{value, display, label_key, group, stage_id, ap_cost, open_days, activity_id, status, hidden, tip_key, drop}`。`group` 取 `main | resource | chip | annihilation | side_story`；`open_days` 为 ISO 星期数组（`[]` 表示每天开放）：
  - 常驻 `resource` 与 `chip` 项关联 `resource_collection`：其状态为 `open` 时直接 `status:"open"`，为 `upcoming/expired/null` 时回落各自 `open_days`（在 `open_days` 内或数组为空 → `open`，否则 `closed_today`）。主线、剿灭及常驻隐藏项不关联 `resource_collection`。常驻 `tip_key` 按 WPF 原键下发，今日开放摘要按 `label_key` 翻译关卡名称。
  - 活动关 `group:"side_story"`、`open_days:[]`、`activity_id` 为分组 key、`label_key/tip_key` 为 `null`、`display/drop` 取 API 原值（`Display` 空回落 `Value`，非字符串 `Drop` 为 `null`），同样用 `stages.json` 补 `stage_id/ap_cost`，`status` 取所属活动 `upcoming/open/expired`；已过期活动关仍返回，由前端按 P2.3 语义过滤。相同 `value`（含撞常驻代号）按 API 顺序保留首条。
  - `MinimumRequired`（兼容小写键，关级缺失回落组级）保留在内部 `ActivityStageItem` 且首版**不按 core 版本过滤**；`miniGame` 原始节点保存在 `ActivityClientSection::mini_game` 供 017 直接复用同一缓存/解析模型，不建第二套下载器。
- `resource/stages.json` 仅做元数据补全、不做全量下拉源（也不向 `stages` 混入 `stages.json` 里的历史活动关）：按大小写不敏感 `code` 建索引（同一 `code` 的普通行与 `stageId` 以 `tough_` 开头的磨难行分开保存，同类多条取首条）。无编号 `CE/LS/CA/AP/SK` 不在表中，其 API `stage_id/ap_cost` 保持 null；`12-17-HARD` 等无精确行且以 `-HARD` 结尾的值去后缀优先取 `tough_` 行；其余精确命中返回原 `stageId` 与原 `apCost`（含剧情关的 `0`）。`stages.json` 缺失时元数据为空；文件存在但损坏（非 JSON 数组）时保留上一份有效内存数据并告警。
- 缓存失效同时检查 `stages.json` 指纹（存在性/大小/mtime）与 `version.json` 内容：因 zip 解压可能保留原 mtime，对齐 WPF `StageApCostHelper` 把 `version.json`（`last_updated` 提交标记）作为资源更新信号（内容比较避免同尺寸快速重写时 mtime 不变），并保留 stages 的 mtime/size 兜底手工替换。模块另提供对齐 WPF `StageApCostHelper.GetApCost` 的内部查询 `ap_cost_for`（大小写不敏感、去末尾 `-Hard/-Normal`、仅 `apCost>0`、`CE/LS/CA/AP/SK` 返回系列最低消耗下界）与纯函数 `migrate_legacy_resource_stage`（仅 `CE-6→CE`、`LS-6→LS`、`CA-5→CA`、`AP-5→AP`、`SK-5→SK`），用于 P2.3 非手动模式的关卡规范化。
- `resource_dir` 解析同公招词典：`--core-dir > MAA_CORE_DIR > 可执行文件目录` 探测命中（含 `--skip-core`）即取其 `resource/`；未命中或目录不可用时仅按空元数据返回常驻骨架。`client_type` 每次请求读取当前配置，客户端切换下一次请求生效。活动缓存目录固定为 `data_dir / "cache" / "gui"`（不受 core 是否装载或 `--skip-core` 影响）。

### 基建方案目录与导入

- **来源与逻辑 ID**：内置方案取 `<core_dir>/resource/custom_infrast/` 的顶层 `.json`（不进子目录），导入方案取 `<data_dir>/infrast/`。[InfrastPlanStore](../../webui/src/resources/infrast_plan_store.cpp) 分配的 `id` 是逻辑 ID——`builtin/<单段文件名>.json` 或 `imported/<32 位小写十六进制>.json`——不是操作系统路径；文件名规则与 Copilot 上传一致（单段、`.json` 大小写不敏感、≤ 255 字节、不以点开头、无路径分隔符与控制字符），导入目录只认 daemon 生成的文件名。导入时的原始上传名仅用于展示，旁存为 `<data_dir>/infrast/.meta/<32hex>.json`（每个导入文件独立元数据，原子写入，避免并发写共享索引）；读取时校验该目录与文件均为非符号链接普通文件，元数据缺失或损坏时 `filename` 回退为 daemon 生成名。
- **校验上限**（内置与导入共用）：单文件 1 MiB、JSON 深度 64、`plans` 为 1–64 项、每计划 `period` ≤ 48 且每项恰 2 个时间、`title` ≤ 256 字节、其余文本 ≤ 4096 字节；时间接受 `H:mm` / `HH:mm`（00–23 时、00–59 分）并归一为 `HH:mm`。导入和写入均拒绝跨午夜区间（`start > end`），相等时覆盖该分钟。未知字段全部保留；拒绝 NUL 字节。校验失败的文件在列表中跳过并写 daemon 日志（部分可用），详情返回 `404 not_found`。
- **列表与详情**：`GET /api/resources/infrast-plans` 返回摘要，`index` 恒为 `plans` 数组下标（对齐 WPF `plan.Index = i`），缺省文本字段为 `null`，`period` 统一为 `[["HH:mm","HH:mm"], …]`；`filename` 内置为实际文件名、导入为原始上传名（元数据缺失时回退生成名），`name` 是展示回落（`title` 非空取 `title`，否则 `filename` 去扩展名），`label_key` 仅对 WPF 五个内置预设给出 `Infrast.Preset.*`、其余为 `null`。`GET /api/resources/infrast-plans/{id}` 返回 `{id, source, filename, document}`，`document` 是已验证的完整文档（编辑器回显与诊断用）。httplib 在路由匹配前对 path 做百分号解码，正则路由另有 256 字节路径上限，超长 ID 落到未知 `/api` 路由的 JSON 404。
- **导入**：`POST /api/resources/infrast-plans` 的 `filename` 只做展示与扩展名校验，不参与路径拼接；服务端生成独立文件名，原子写入 `<data_dir>/infrast/`，落盘内容是校验通过的 `document.dump()`（core 与校验器读同一份字节），不覆盖既有文件、不触碰内置目录；展示用元数据写入失败只记日志并回退生成名，不使已成功的导入失败。首版不提供删除接口。
- **安全边界**：目标文件 `symlink_status` 必须是普通文件（拒绝符号链接与目录），导入目录及其 `.meta` 目录 `symlink_status` 必须是目录；内置目录允许是用户资源布局中的符号链接。读取不缓存、不持任务运行锁、不调用 MaaCore、不联网。
- **任务参数联动**：`Infrast.filename` 保存逻辑 ID（或受控目录内的旧绝对路径），仅当 `mode` 为 core 的 `Mode::Custom = 10000` 时校验，其余模式 core 忽略这两个字段。写入前（`PUT /api/tasks`、`PUT /api/tasks/{index}/params`、`PUT /api/config`）解析并规范化回逻辑 ID，手动模式校验 `plan_index ∈ [0, plan_count)`，失败返回 `400 invalid_task_entry {index, field, reason}`（`reason` 取 `missing_field` / `infrast_plan_not_found` / `infrast_plan_out_of_scope` / `invalid_infrast_plan` / `infrast_plan_index_out_of_range`）；`POST /api/start` 与日程预览只复核本轮执行的方案，失败返回 `409 infrast_plan_unavailable {index}`；追加与热更新前再解析一次，把 `filename` 展开为绝对路径并复核（回滚快照同样展开），任何情况下都不把逻辑 ID 下发 core，解析失败时不下发也不落盘。旧绝对路径仅在 `parent_path()` 与两个受控目录等价（`std::filesystem::equivalent`）时迁移，目录外、相对路径与 `..` 一律 `infrast_plan_out_of_scope`。读路径不改写，旧值保持到下一次保存。自动选班由 [InfrastPlanResolver](../../webui/include/tasks/infrast.h) 提供同一次读取的路径、计划名和时段，规则见[任务级 GUI 状态](#任务级-gui-状态与自动公招)。

### 鉴权与错误

鉴权（M1 httplib 装配已实现；M1 前端收尾轮修订）：`set_pre_routing_handler` 单点校验，覆盖 REST（`/api`）与 WS 升级（`/ws`），**静态 SPA 壳放开**——前端产物开源无机密，数据全在 API/WS 鉴权后，远程无凭据冷开由前端门页引导输入 token，而非裸 401；loopback 免验按**请求来源**（`remote_addr` 为回环）而非监听地址；非 loopback 校验 `Authorization: Bearer <token>` **或** `?token=` 查询参数（两者等价——浏览器导航带不了 Authorization 头，desktop 壳与远程页面靠后者）。token 融入三层优先级（CLI `--token` 最高）并首次启动生成写入配置；非回环监听且 token 为空时拒绝启动。

调试免鉴权逃生口（[D15](000-overview.md)）：仅 Debug 构建（未定义 `NDEBUG`）识别环境变量 `MAAWEB_DEBUG_NO_AUTH`（严格等于 `"1"`）；`HttpServer` 构造时快照开关，`/api` 与 `/ws` 跳过 token 校验并在启动日志输出 warning。Release/RelWithDebInfo/MinSizeRel 编译后恒为 `false`；该开关不改变 token 生成/保存、配置 API 明文语义、非回环监听启动检查与静态壳策略。用于无凭据本地 HTTP/WS 冒烟与自动化测试，发布构建禁止依赖。

错误体（M3 code 化，全套 REST 端点统一）：`{"error":"<stable_code>","params":{...}}`（无参数时省略 `params`；`params` 只承载下标/类型/版本等动态数据，不承载已渲染文案或 OS 错误详情；人读详情只写 daemon 日志）。错误码目录：
- 通用 / HTTP：`invalid_json` / `invalid_start_request` / `unauthorized` / `not_found` / `payload_too_large` / `invalid_task_index` / `internal` / `core_not_ready`
- Copilot 上传与执行见 [Copilot 单作业](#copilot-单作业)。
- 连接：`missing_field` / `invalid_adb_path` / `invalid_touch_mode` / `invalid_config` / `invalid_extras` / `connect_submit_failed` / `connection_not_configured`；`task_running` 共用 409
- 配置：`config_not_object` / `config_version_invalid {supported}` / `config_version_unsupported {version,supported}` / `config_gui_invalid` / `config_listen_missing` / `config_listen_invalid` / `config_token_invalid` / `config_game_invalid` / `config_connection_invalid` / `config_client_type_invalid` / `config_third_party_invalid` / `config_write_failed` / `invalid_task_queue` / `invalid_task_entry {index,field,reason}`
- 任务队列 / 状态机：`not_connected` / `task_running` / `not_running` / `no_enabled_tasks` / `no_runnable_tasks` / `unknown_task_type {index,type}` / `task_append_failed {index,type}` / `start_failed` / `stop_failed` / `disconnect_failed` / `invalid_task_params` / `task_not_found {index}` / `task_structure_locked` / `task_params_rejected {index,type}` / `client_type_locked` / `screenshot_failed`
- 基建方案：`invalid_infrast_request` / `invalid_infrast_filename` / `invalid_infrast_plan {field,reason}` / `infrast_plan_too_large` / `infrast_plan_write_failed` / `infrast_plan_unavailable {index}`；`invalid_task_entry.reason` 另含 `infrast_plan_not_found` / `infrast_plan_out_of_scope` / `invalid_infrast_plan` / `infrast_plan_index_out_of_range`

前端 `lib/api/error-message.ts` 统一将 `code` 映射为 `Message`：连接专属码用 `Web.Connection.Error.*`，其余用 `Web.Error.*`，`invalid_task_entry.reason` 用 `Web.Error.TaskReason.*`，未知码、非 JSON 响应和网络异常有兜底文案。基建方案错误码与新增 `reason` 已登记对应 `Web.Error.*` / `Web.Error.TaskReason.*` 文案。

## 配置 schema（M1 落地，M2 增 `connection.extras`，含全局 `game.client_type`）

`config/maaweb.json`，顶层带 `version` 字段：

```jsonc
{
  "version": 1,
  "listen": { "host": "127.0.0.1", "port": 9527, "token": "…" },
  "game": { "client_type": "Official" },
  "third_party": {
    "report_to_penguin": true, "penguin_id": "",
    "report_to_yituliu": true, "yituliu_id": ""
  },
  "connection": {
    "adb_path": "", "address": "", "touch_mode": "minitouch", "config": "General",
    "address_history": [], "retry_on_disconnected": true, "allow_adb_restart": true,
    "allow_adb_hard_restart": true, "adb_lite": false, "kill_adb_on_exit": false
  },
  "task_queue": [ { "type": "Fight", "enabled": true, "params": {}, "name": "1-7 刷铁" } ],
  "gui": { "close_to_tray": false }
}
```

- `PUT /api/config` 由 [`tasks::ConfigUpdate`](../../webui/src/tasks/queue_control.cpp) 统一预检。先调用 [`config::validate_config_fields`](../../webui/src/config/config_store.cpp) 按顶层对象、`version`、`gui`、`listen`、`listen.token`、`game`、`connection`、`third_party` 的顺序校验。再按新配置的客户端和连接模式校验并规范化一次 `task_queue`，所有条目通过后才解析自定义基建方案。校验失败时不触发断连、改参或写盘。
- 队列比对、热更新、整份提交共用同一份规范化文档。自动连接期间比对时忽略执行记录，提交时再合并，响应与提交结果一致。`task_queue` 缺席时按空队列比对，保存时保留缺席，显式 `null` 返回 `400 invalid_task_queue`。仅在自动连接启动中或任务运行中读取并规范化旧队列，空闲时可整份替换损坏的旧队列。启动装载与壳只读探测均不执行 PUT 校验。
- `PUT /api/config` 保存成功后，[`restart_hint`](../../webui/src/config/config_store.cpp) 将未受 CLI 覆盖的监听地址（host、port）和 token 与 daemon 启动时的生效值比较。任一不同即返回 `restart_required:true`，重复保存仍提示重启，全部改回运行值后返回 `false`。清空或省略 `listen.token` 时，下次启动会重新生成 token。
- `--listen` 和 `--token` 分别覆盖监听地址和 token。被覆盖的字段只比较本次保存前后的值，有变化才返回 `warning`。一次保存可以同时触发重启提示和 CLI 覆盖警告。
- `connection`：连接页显式提交成功后合并保存，保留未知字段。上述新增字段均可缺席，版本仍为 1。PUT 校验配置名为字符串、历史为最多 5 项的字符串数组、五个高级选项为布尔值。历史按最近成功地址优先去重。高级选项仅存储，实例选项与重连行为分别见 [004](004-connection-settings.md) C2/C3。自动连接时按上方连接参数规则解析。MaaFw 的 `control_unit` / wlr socket 等依赖 `extras`；前端清空 extras 时删除该键。
- `third_party`：可选对象，四个字段均可缺省，默认值见上；不升级 `version`，旧文件不强制补写。PUT 校验开关为布尔值、ID 为字符串，未知字段透传。企鹅投递成功时，仅在最新配置的 `penguin_id` 缺失或空白时原子写回；整份 PUT 仍按提交顺序替换，可能覆盖之前写回的值。全局字段暂不注入任务；`Fight` / `Recruit` 仍按逐任务开关和 ID 执行，见 [013 S3](013-task-settings-linkage.md)。
- `task_queue[].gui` 为可选扩展，保持 `version: 1`，无需迁移旧配置。降级到尚未支持该字段的 daemon 前需移除条目级 `gui`，否则旧版队列校验会拒绝该键。[027](027-schedule-kernel.md) 在 `gui` 内新增 `infrast` / `mall` / `award` 段（含 `records`），全部可选、同样保持 `version: 1`（[000](000-overview.md) D27d）；`records` 由 daemon 独占写，PUT 提交的值被 daemon 现有值覆盖。
- `game.client_type`：手动连接、自动连接和任务参数派生统一经 `config::doc_client_type` 读取。合法取值及服务器映射：`Official`、`Bilibili` → `CN`，`YoStarEN` → `US`，`YoStarJP` → `JP`，`YoStarKR` → `KR`，`txwy` → `ZH_TW`。
- 旧 `connection.client_type`：**不自动迁移**（暂不加配置迁移/版本变更）；仅当 `game.client_type` 缺失/非法时作只读兼容回退，`game.client_type` 存在时被忽略；设置页保存 `game` 或连接表单在已有 `game` 时会清理该旧键。任务 params 中旧的 `client_type`/`server` 在注册表校验时忽略并清理，daemon 在启动/追加/热更新前按全局值覆盖注入。
- 客户端类型切换：任务运行中或自动连接启动中拒绝修改（`409 client_type_locked`）；空闲已连接时先断开，失败返回 `502 disconnect_failed` 且不保存。下次连接或启动使用新客户端类型。后续支持客户端专属资源时需补充重载或重启提示。

- 默认路径 `<可执行文件同目录>/config/maaweb.json`（`--config` 覆盖）；数据根目录同为可执行文件同目录，`logs/maaweb.log` 放主日志、`debug/events.log` 放事件流、`cache/` 与 `debug/asst.log` 归 core 使用。
- 落盘：更新时滚动 `.bak`，同步写临时文件并原子替换（POSIX 0600），成功后才更新内存；未知字段原样透传。
- 启动：已有主文件无法读成 JSON 对象时，尝试从 `.bak` 恢复并回写，备份不可用则拒启。主文件为合法对象但 `version` 不受支持时直接拒启，不采纳备份或自动迁移。
- WPF 导入器（P1）：存在 `maaweb.json` 时不读旧文件；否则提示一次性导入 `gui.json` / `gui.new.json`（规划归 [018](018-global-settings-parity.md) 配置管理/导入导出）。
- **规划中的 schema 扩展**（落地前先同步本文件与 `version`/迁移策略，不改变未知字段透传原则）：`copilot`（[016](016-copilot-parity.md)）；工具箱 `tools.*`（[017](017-toolbox-parity.md)）；`startup`/`game.runtime`/`notifications`/`third_party` 扩展/`remote_control`/`gui.performance`/配置档案（[018](018-global-settings-parity.md)）；日报存储/配置（[019](019-daily-report.md)）；`update` 域与凭据加密（[020](020-update-parity.md)）。

## Windows x64 增量发布（D25）

`windows-release` 通过 CMake install 和 CPack ZIP 使用同一份运行时文件清单。将 `MaaWeb.exe`、`MaaWebUI.dll`、`MaaWebDesktop.dll` 平铺至原版 MAA 根目录，复用同目录的核心和资源。第三方库静态链接，系统提供 MSVC CRT 和 WebView2 Runtime。新增依赖时需检查发布产物的 DLL 导入表，避免触发原版启动器的未知 DLL 检查。

## Linux x86_64 增量发布（D26）

`linux-release` 继承嵌入式 Release 构建，使用 vcpkg `x64-linux` 和系统 GTK、WebKitGTK。CMake install 与 CPack TGZ 将 `MaaWeb`、`libMaaWebUI.so`、`libMaaWebDesktop.so` 平铺至官方 MAA 解压目录，保留原版 `maa`、核心及资源。

安装时将 `MaaWeb` 的 `INSTALL_RPATH` 设为 `$ORIGIN`，让动态加载器从入口所在目录解析两个共享库。MaaCore 仍由 Native 适配器按完整路径动态装载。验收时清除 `LD_LIBRARY_PATH`、`MAA_CORE_DIR`、`MAAWEB_FRONT_DIR`，从其他目录启动并确认 `/api/status` 报告 `native`。

## core 装载约定

查找顺序（与配置三层优先级原则一致，CLI 显式最高）：`--core-dir` 启动参数 → `MAA_CORE_DIR` 环境变量 → 可执行文件同目录。
目录内应含 `MaaCore.dll`/`libMaaCore.so` 与 `resource/`；`AsstSetUserDir` 指向用户数据目录，`AsstLoadResource` 传 resource 的**上级目录**。资源按客户端分组/平台差异加载（含 PC 模式 `platform_diff/PC/resource` 与外服 `platform_diff/PC/global/<client>/resource`）的规则与重载/重启策略见 [013](013-task-settings-linkage.md) S4、[004](004-connection-settings.md) C3 与 [020](020-update-parity.md)，落地前补入本文件 core 装载说明。
任一环节失败 → 结构化错误（哪个路径、缺什么、怎么修），禁止半初始化状态。
Native 装载直接使用 `CoreDirProbe` 返回的 `lib_path`（命中目录内的动态库完整路径，符号链接原样保留）。

`CoreNative::load` 只在实际装载失败时读取系统错误，不额外加载或卸载 MaaCore。错误码仍为 `dlopen_failed`，`detail` 包含库路径、系统错误和[修复建议](../../webui/src/core/load_diagnostics.cpp)。Windows 立即保存 `GetLastError()`，用 `FormatMessageW` 取系统文本并转成 UTF-8。126 提示检查依赖 DLL 和 VC++ 运行库，193 提示检查架构，127 和 1114 分别提示入口点和初始化失败。Linux / macOS 保留 `dlerror()` 原文，能识别缺失依赖时列出文件名和检查命令（`ldd` / `otool -L`），位数或架构不匹配时单独提示。错误文本只用于诊断，启动决策仍依据结构化结果和目录来源。

装载与降级（D20）：`--skip-core` 显式 Stub；**`--core-dir` 显式给出时独占候选链**（CLI 显式即整体覆盖，不做链内回落），探测或装载失败一律拒启——显式意图不容静默回落；非 skip 自动探测（env / exe 同目录）命中后 `dlopen` → 失败警告 + 降级 Stub，未命中警告 + 降级 Stub；降级事实经 `core_mode` 如实上报。

## desktop 模块结构

Windows 和 Linux 托盘验收见 [024](archive/024-sdl3-tray.md)。WebView 依赖由仓库内 overlay port 固定上游 master commit 并提供 `webview::core_static`（`find_package(webview CONFIG REQUIRED)`，见 [000](000-overview.md) D22），`desktop` 直接链接该 target；Windows 的 WebView2 头文件来自 vcpkg `webview2-sdk`，禁止 configure 期 FetchContent。壳侧探测/开窗目标解析由 `libMaaWebUI` 导出（`main/shell_target.h`：只读三层配置解析 `resolve_shell_target` + `probe_daemon` + `request_daemon_shutdown`；`main/paths.h`：可执行文件路径），后台进程平台封装在 `entry/src/daemon_process.*`，desktop 库负责窗口与托盘，不读取配置/token、不链接 `MaaWebUI`、不直接发业务 HTTP。

### 依赖与链接（D24）

- 托盘使用 vcpkg `sdl3`，在 `vcpkg.json` 以 `overrides` 显式 pin `3.4.22`（当前 baseline `ab416f89` 即该版本），声明 `default-features: false` + Linux `features: [{ name: "dbus", platform: "linux" }]`，不引入 alsa/pulseaudio/pipewire/wayland/x11 等默认依赖；另在顶层显式声明 `{ "name": "dbus", "default-features": false, "platform": "linux" }` 关闭 dbus 的默认 `systemd` feature（避免拉入 libsystemd 及其依赖链，SDL 仅需客户端 libdbus）。Linux 托盘使用 GTK3 AppIndicator， 不需要 X11/Wayland 窗口后端，portfile 关于未启用窗口后端的提示可忽略。禁止用本地 SDL 源码 `add_subdirectory` 或 FetchContent，也不用 `overlay-ports` 切 preview 版。
- `desktop` 私有链接 `SDL3::SDL3`，公开头不暴露 SDL 类型。D25/D26 发布预设静态链接第三方依赖。开发时如使用动态 SDL，`--no-gui` 也需能加载该库，但不初始化 SDL。
- 仅在包含 SDL 头的 `.cpp` 中、包含前定义 `SDL_MAIN_HANDLED`（不放进公开头文件，不影响 `entry` 的 `wmain`）；主线程首次初始化前调 `SDL_SetMainReady()`，再 `SDL_Init(SDL_INIT_EVENTS)`，**不启用 `SDL_INIT_VIDEO`**（避免 SDL 触碰 Cocoa `NSApp` delegate / 视频窗口后端）。所有托盘 API 与 `SDL_PumpEvents()` 都在主线程执行。

```
desktop/
├── include/desktop/        # export.h（SHARED 导出宏）/ shell.h（ShellOptions：窗口 + 托盘开关/文案/动作与状态回调 + run_shell）
└── src/
    ├── shell.cpp           # 窗口生命周期：zserge-webview（window 恒 nullptr）
    ├── devtools.cpp        # MAAWEB_DEVTOOLS 严格等于 "1" 时向 webview_create 传 debug
    ├── tray.cpp            # SDL 生命周期、菜单、平台窗口钩子和定时器
    ├── indicator_watch.h   # Linux GIO 监测托盘注册状态
    └── notify/             # 规划：系统通知 provider（WinRT Toast / libnotify / UserNotifications；SDL 3.6 Toast 仅作后续候选）
```

当前窗口固定标题 `MaaWeb`、初始 1280×800、单窗口可缩放；不做窗口位置记忆、自动打开 DevTools 或远程调试端口。可选布尔字段 `gui.close_to_tray` 默认 false，启动桌面壳时只读解析。手动隐藏不受该开关影响。

### 托盘、事件泵与关窗常驻

- **与 `webview_run` 共存的事件泵**：主窗口保持 `webview_create(debug, nullptr)` + `webview_run(w)`。托盘不接管主循环，也不另起 SDL 线程，而是在 `webview_run` 运行期间用**主线程定时器**周期调用 `SDL_PumpEvents()`（Windows 用 `SetTimer`/主线程消息定时器；Linux 用 `g_timeout_add_full` 挂到 webview 默认 GLib main context；周期 50ms，防止重入）。`3.4.22` 的 `SDL_PumpEvents` 在无 video 子系统时仍执行 D-Bus 派发（驱动 Linux 托盘回调）与托盘维护；Windows 必须在 `SDL_Init` 前设 `SDL_HINT_WINDOWS_ENABLE_MESSAGELOOP="0"`，禁止 SDL 的 `PeekMessage` 泵抢走 `webview_terminate` 投递的 `WM_QUIT` 或重复分发消息，Win32 托盘窗口消息由 `webview_run` 的 `GetMessageW/DispatchMessageW` 分发到 SDL 过程。
- **固定菜单与原地更新**：M4 菜单固定为 `Start`、`Stop`、分隔符、`显示窗口/隐藏窗口`、`退出`（`TrayMenu` 描述收敛）。`3.4.22` 无 `SetTrayMenuOpenCallback`（Linux 后端也不支持打开前回调），因此只原地调用 `SDL_SetTrayEntryLabel` / `SetTrayEntryEnabled` / `SetTrayEntryChecked`，按状态签名去抖后写回，不在菜单弹出时增删项（`TrackPopupMenu` 模态循环内仍可能触发 `WM_TIMER`）。`3.4.22` Windows 左键与右键均弹出菜单，无单独左键直接恢复回调（左键直接恢复留作后续 SDL 3.6 正式版或原生补丁优化）。托盘图标由 `SDL_LoadPNG_IO` 从内嵌 PNG 字节生成 `SDL_Surface*`。
- **Linux 降级**：SDL 3.4.22 通过 GTK3 动态加载 `libayatana-appindicator3.so.1` 或 `libappindicator3.so.1`。GIO 监听 `org.kde.StatusNotifierWatcher`，收到信号或每秒异步检查 Host 和当前 PID 对应的托盘项。未确认时禁用隐藏，失去服务时恢复窗口。
- **控制**：`ShellOptions` 注入回调。`entry` 单个可取消线程立即查询状态，随后每 2 秒查询。启停串行且优先，完成即刷新。状态、开始、停止超时分别为 1、10、3 秒。空闲只允许开始，starting 或 running 只允许停止，未知或提交中禁用两项。菜单按系统语言选中英文，失败原因显示 10 秒并写 stderr。
- **窗口**：Windows 子类化拦截 WM_CLOSE，放行会话结束；GTK3 监听 delete-event 和 destroy。隐藏保留 WebView 与 WS。托盘退出调用 webview_terminate，移除定时器和监听后依次销毁托盘、SDL、WebView。
- **归属**：探测结果的 PID 必须与子进程一致，15 秒后仍装载的 503 同样处理。正常退出时只向仍存活的自启进程发送带预期 PID 的停机请求。

### 系统通知与 Overlay 边界（不因 D24 扩张）

- 系统通知按 [018](018-global-settings-parity.md) G3 在 daemon 侧做通知路由与策略，`desktop/src/notify/` 只承担本机系统 Toast 的 provider 投递（首选 WinRT Toast / libnotify / UserNotifications），不在本轮使用 SDL 3.6 `SDL_notification` API（macOS 裸可执行文件不在 `.app` bundle 时也不支持 UserNotifications，必须显式降级）。daemon `--no-gui` 进程不跑 SDL 事件泵。
- Overlay 仍按 [003](003-backlog.md) P2 的“Windows 置顶小窗 + 独立轻页面 + click-through”单独立项：优先使用 webview 自建小窗 + Win32 原生窗口样式与 `WEBVIEW_NATIVE_HANDLE_KIND_BROWSER_CONTROLLER` 设置 WebView2 背景/命中属性，不嵌入 SDL 窗口，也不在本期引入 SDL 自绘文本栈。

## front 模块结构

```
front/
├── components.json          # shadcn-svelte 配置（nova 风格、neutral 基色、lucide 图标）
├── vite.config.ts            # dev 代理：/api、/ws → webui daemon
└── src/
    ├── main.ts / App.svelte  # SPA 入口，挂载 sv-router
    ├── app.css               # Tailwind 4 + shadcn 主题变量（oklch，亮/暗双主题）+ Noto Sans 变量字体
    ├── routes/               # sv-router 文件路由（index、copilot、debug、tools/{index,layout,recruit,operbox,depot,gacha,peep,minigame,tutorial-challenge}、settings/{game,connection,appearance,advanced}）。路由表由 Vite 插件构建期生成，设置分区规划见 018-global-settings-parity.md
    └── lib/
        ├── api/              # daemon 客户端单例：client.ts（含 apiFetchBlob 截图）、error-message.ts（code→i18n）、token.ts、ws.svelte.ts（WS 重连）、status.svelte.ts（快照）、connect.svelte.ts（连接会话；不含 client_type，由全局设置注入）、connect-call.ts（连接提交 + async_call 定音）、tasks.svelte.ts（队列会话：描述符/队列/dirty/保存/start/stop/运行态轮询，条目重命名/复制/删除/拖拽重排 `reorderTask`）、infrast-plans.svelte.ts（基建方案目录与导入）、run-log.svelte.ts（日志 store：环形缓冲 1000，重连清空）、debug-events.svelte.ts、types.ts
        ├── tasks/            # 前端任务逻辑：task-entry.ts（条目展示名/重命名规范化/复制命名）、param-schema.ts（descriptor 字段校验 / 标签与枚举文案 / 设施清单）、param-layout.ts（常规/高级分组、字段联动显隐/禁用、tooltip 键、主题相关动态候选项）、infrast-params.ts（基建房间表、方案选择与自动选班偏好、阈值百分比、菲亚梅塔目标、新建默认值）、param-form-status.svelte.ts（草稿错误桥）、log-format.ts（时长格式）
        ├── tools/            # 小工具会话：peep.svelte.ts（牛牛监控：自动连接、目标 FPS 拉帧循环、失败重试与停止）
        ├── components/       # layout/（应用壳导航）、auth-gate、connection-dot、tasks/（queue-list、queue-item、param-form、param-*-field（含 param-difficulty-field）、param-help、raw-params-editor、fight-form、infrast-form、infrast-plan-field、infrast-facility-field、infrast-fiammetta-field、infrast-import-dialog、log-view、log-card、run-summary）、tools/（tool-placeholder）、ui/（shadcn-svelte 组件按需引入）
        ├── i18n/             # 手写 i18n：index.svelte.ts（t/tm/locale/时间格式）+ locales/{zh-cn,en-us}.ts + README（D21）
        ├── nav.ts            # 应用级导航单一数据源（桌面 Tabs 与移动 Drawer 共用）
        └── utils.ts          # cn() 等 shadcn 工具
```

- **UI 栈（D18）**：Tailwind CSS 4（`@tailwindcss/vite`，CSS-first 配置）+ shadcn-svelte。组件源码按需拷入 `$lib/components/ui`，不依赖运行时组件库；bits-ui 为无头底座，`shadcn-svelte` / `tailwind-variants` / `tw-animate-css` / `mode-watcher` 随附。
- **i18n（D21）**：手写 `lib/i18n/`（模块级 `$state` locale + 类型化扁平字典），模板直接 `t(key, params)`；运行时状态存 `Message`（`{ key, params }`）而非已渲染文本，语言切换即时生效。键规范：与 MaaWpfGui 概念一致时复用其键名与译文（`scripts/extract-wpf-i18n.mjs` 按需抽取，AGPL-3.0 归属随键保留），Web 专属文案用 `Web.*`；daemon API 错误码文案归 `Web.Error.*`（连接专属沿用 `Web.Connection.Error.*`，任务校验 reason 用 `Web.Error.TaskReason.*`）；`zh-cn` 为基准、`en-us` 由类型约束键齐全；`pnpm i18n:check` 校验键集合与 `{key=}` 嵌套引用（并入 `pnpm check`）；偏好存 `localStorage["maaweb.locale"]`，同步 `<html lang>`。daemon 错误体 code 化已于 M3 落地。
- **路由**：sv-router 文件路由（`sv-router/generated`），保持纯 Vite SPA，不引入 SvelteKit，与 D4 一致；设置页为子路由布局（`/settings` 重定向到连接分区）。
- **运行设置页**：`settings/game.svelte` 通过 `PUT /api/config` 保存全局 `game.client_type`，切换后刷新状态。任务页不显示由 daemon 派生的客户端类型和服务器。
- **连接页**：`settings/connection.svelte` 通过 `lib/api/connect.svelte.ts` 提交 `POST /api/connect`。`connection` 帧记录过程，按 `call_id` 关联的 `async_call` 帧确定结果。成功后尝试读取、合并并保存 `connection`（含可选 `extras`），Stub 模式显示演示横幅。后续规划见[连接设置](004-connection-settings.md)与[全局设置](018-global-settings-parity.md)。
- **自动战斗页 `/copilot`**：`copilotSession` 在当前标签页内存中保留单份草稿与上传结果。选择文件、拖拽或粘贴后本地预览，点击开始时上传校验并用受管文件名执行，编辑后重新上传。执行复用 `tasksSession` 工具互斥、自动连接、停止及状态轮询。通过 `tool_type` 区分正在自动连接的工具，刷新或跨客户端时也可取消 Copilot 启动。日志复用 `runLog` 与 `LogView`，按工具来源、链名和任务 ID 筛选，重连无终态时显示结果未知。
- **长草页 `/`**：
  - **表单与布局**：桌面从左到右为队列与启停按钮、参数表单、日志流，移动端上下堆叠。切换任务回到常规设置；无高级字段时禁用高级页签，原始 JSON 编辑器移至常规页签。Fight 与 Infrast 使用专用表单（常规/高级分区，镜像 WPF 面板），其余类型走通用字段行；Infrast 表单按 `mode` 联动显隐，自定义模式提供方案下拉、导入与自动选班。已保存的排班通过[单项预览](../../front/src/lib/api/schedule.svelte.ts)按服务器分钟刷新，未保存的排班提示保存后预览。设施顺序存 `gui.infrast.rooms`（详见[任务级 GUI 状态](#任务级-gui-状态与自动公招)）。
  - **队列交互**：行内提供复制、重命名、删除，右键菜单提供上移、下移。拖拽重排由 `tasksSession.reorderTask` 同步选中项与条目状态，运行中锁定结构。
  - **保存与同步**：`tasksSession` 显式保存队列，按 `live_indices` 标识热更新。运行中用 `task_chain`、`completed` 跟踪进度，每 3 秒拉取状态，WS 重连后刷新状态和队列。
  - **运行日志**：`runLog` 常驻订阅 `task_chain`、`subtask` 和 `completed`，保留最近 1000 条，重连清空。前端按 `kind` 和当前事件的 `params` 在渲染时生成双语文案，不输出参数摘要。设施序号从 1 开始，回收站产出按回调顺序逐行显示。`stage_drops` 和 `recruit_result` 使用专用卡片，`core_event` 和未知 kind 显示 `what` / `why` 原文。详见[日志展示计划](012-subtask-log-parity.md)。
  - **自动连接与断开**：未连接时点击开始会自动连接，期间锁定结构与保存，可用「取消连接」取消后续启动。每 3 秒查询状态，结合 `task_chain`、`start_failed` 更新界面；缺配置时引导前往连接设置。已连接时日志面板显示「断开连接」，仅空闲时可用，断开后刷新状态。
- **小工具页 `/tools`** 由 `tools/index.svelte` 重定向至 `/tools/peep`，替换当前历史记录。
  - `tools/layout.svelte` 按 WPF `ToolboxView` 顺序显示公招识别、干员识别、仓库识别、牛牛抽卡、牛牛监控、牛杂、牛币（教程关卡）。选中项由子路由决定。窄屏下 Tab 栏可横向滚动，直达、切换或窗口变窄时自动将选中项滚入可视区。
  - 牛牛监控：`routes/tools/peep.svelte` 与 `lib/tools/peep.svelte.ts` 复用 `GET /api/screenshot`（Blob → `createImageBitmap` → canvas），未连接时按配置 `connection` 自动 `POST /api/connect` 并等 WS `async_call` 定音。目标 FPS 1–60 存 `localStorage["maaweb.peep.targetFps"]`。停止、切换工具或离开页面仅中止拉帧（`AbortController`），不停止任务、不断开连接。
  - **仓库识别 `/tools/depot`**：复用全局识别订阅、任务会话与物品目录。顶部展示客户端、上次同步及识别状态，中间按 `sort_id,id` 展示最近成功快照中的物品（含明确的 0），可按多语言名称或 ID 搜索、查看详情和试算库存缺口。缺少目录项时用 ID 和占位图标。底部可启动识别、取消连接、停止本工具或导出。队列识别也刷新库存，离页不停止任务。
  - 仓库导出使用完整成功快照，搜索只影响显示。企鹅物流刷图规划 `{"@type":"@penguin-statistics/depot","items":[{"id":"30012","have":128,"name":"固源岩"}]}` 和明日方舟工具箱 `{id:数量}` 复制为 JSON，剪贴板不可用时提供手动复制。Markdown 和 CSV 以 UTF-8 下载，列为 `ID,Name,Count`。名称跟随界面语言，数量用原始整数。导出在浏览器本地完成。
  - 其余五页复用 `tool-placeholder`。`/tools/tutorial-challenge` 的关卡与商城是否移植，留待[工具箱计划 P3](017-toolbox-parity.md) 决定。
- **Debug 页 `/debug`**：默认事件流，公招识别、干员资源面板提供识别与结果查看。「材料与仓库」保留只读全量目录和库存诊断、缺口试算及正式页入口。`lib/api/recognition.svelte.ts` 全局订阅，面板按需加载，重连或切换客户端后重读已访问的快照。只有当前工具提供停止或取消按钮。`lib/api/{operators,items}.svelte.ts` 管理共享快照与查询；`components/resources/{operator-avatar,item-icon}.svelte` 展示头像与物品图标；支持按多语言名称和 ID 搜索、筛选、分页、查看原始条目与刷新。
- **开发流**：`pnpm dev` 由 Vite 将 `/api`、`/ws` 代理至 webui daemon，目标地址可用环境变量 `MAAWEB_DEV_SERVER` 覆盖（默认 `http://127.0.0.1:9527`）；`pnpm build` 产物 `front/dist` 交 webui 静态挂载。
- **发布形态（D19）**：`MAAWEB_EMBED_FRONT=ON` 构建经 CMakeRC（vcpkg `cmakerc`，OBJECT 库 PRIVATE 链入）把 `front/dist` 编入 `libMaaWebUI`（preset `vcpkg-embed`）；`front/dist` 残缺即 configure 报错。运行时来源解析序：`MAAWEB_FRONT_DIR`（env 逃生口，指向不存在即拒启）> 嵌入资源 > 目录搜索链（仅未嵌入构建可达）。嵌入模式以 catch-all GET/HEAD 处理器直读内存 FS（httplib mount 只认文件系统；注册序在 `/api` `/ws` 具体路由之后），静态路径未命中时，无扩展名的路径回退到 `index.html`，带扩展名的路径返回 404；缺少 `index.html` 时仅关闭回退；缓存头 `assets/*` immutable（文件名含内容 hash）、`index.html` 及其余 no-cache。
- 日志流长列表使用 `@tanstack/svelte-virtual` 虚拟滚动（M3 已落地）。

## 技术事实备查

- MaaCore = `Asst*` C API（`include/AsstCaller.h`），SHARED 动态库；本仓库**不是** MaaFramework 的 `Maa*` API。
- 回调为创建实例时注入的单函数，消息 = `AsstMsgId` + JSON 详情字符串；`AsstMsg` 枚举见 `src/MaaCore/Common/AsstMsg.h`。
- 任务类型全集（`AsstAppendTask` 的 `type` 串）参考 `src/MaaWpfGui/Services/MaaService.cs` 的 `AsstTaskType`。
- cpp-httplib 为阻塞 I/O、一线程一连接；本场景连接数个位数，可接受，但 handler 内禁止长阻塞（长操作一律异步 + WS 回报）。
