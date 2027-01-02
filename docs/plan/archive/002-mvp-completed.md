# 002 · MVP 里程碑完成记录

> 归档自 [MVP 里程碑](../002-mvp.md)，涵盖 M0–M3 和 M4 已完成项。M4 仍在进行，剩余真机和平台验证见现行里程碑。历史实现与现行契约有差异时以 [001](../001-architecture.md) 为准。

## M0 · 立项清理

- [x] `git init`（首次 commit 已入库）
- [x] `vcpkg.json`：移除 `mstch`（D5），加入 `doctest`
- [x] 前端引入 Svelte 5（`@sveltejs/vite-plugin-svelte`、`svelte-check`、`check` 脚本）
- [x] CMake 拓扑（D3 修订版）：单二进制 `MaaWeb`（entry）链接 `MaaWebUI` / `MaaWebDesktop` 两个 SHARED 库
- [x] 残留清理：`webui/src/hello.cpp`、`front/src/lib/Counter.svelte`、`desktop/src/webview.cpp` 占位文件
- [x] CMake：`enable_testing` + doctest 注册（`ctest` 可跑，允许空壳）
- [x] front：Vite dev 代理指向 webui（`/api`、`/ws`，目标可用 `MAAWEB_DEV_SERVER` 覆盖），确立浏览器内开发流
- [x] 前端 UI 基建（D18）：Tailwind CSS 4 + shadcn-svelte（nova 风格，已引入 button/tabs）+ Noto Sans 变量字体
- [x] 前端路由：sv-router 文件路由，`/` 与 `/copilot` 占位页可切换
- [x] README 骨架：一段定位 + 构建 + core 装载说明

**验收**：`cmake --preset vcpkg && cmake --build build && ctest --test-dir build` 全绿（允许空测试）；`pnpm build` 产物可被 webui 挂载路径访问；dev 代理下 `pnpm dev` 页面与 webui API 联通。

## M1 · daemon 骨架

- [x] webui 进程化：参数（`--listen`、`--core-dir`、`--skip-core`）、spdlog 初始化、信号处理
- [x] cpp-httplib：静态 SPA 与前端路由回退开放；`set_pre_routing_handler` 对 `/api` 和 `/ws` 按请求来源鉴权，回环免验，其他来源需 Bearer 或 `?token=`。WS 每连接有界排队，满时优先淘汰最旧可丢帧，无可丢帧则关闭慢连接。详见 [001 事件流](../001-architecture.md)。
- [x] 事件总线：`EventBus::publish_raw` 仅拷贝回调消息并无锁入队，消费线程负责归一化、广播、落盘和通知监听者。
- [x] 配置：`config/maaweb.json` 读写 + `.bak` + 版本号校验 + token 生成（`--config` 路径覆盖、三层优先级合并 CLI > 配置 > 默认、首建完整骨架、未知字段透传、PUT 整份替换 + 严格校验、损坏 `.bak` 恢复 / 双坏拒启、`restart_required` 与 CLI 覆盖 warning、POSIX 0600、tmp+rename 原子写）
- [x] 前端：应用壳收尾——布局骨架、WS 客户端封装、token/URL 处理、断线重连 + 快照补发（路由骨架已于 M0 落地，见 [001](../001-architecture.md) front 模块结构）；实现要点——`lib/api/` 单例（指数退避 1s 起步 ×2、cap 15s、连上重置；WS 失败探针 `GET /api/status` 归因 401/离线并停/续退避；重连成功拉 status 快照）、token 经 `?token=` 捕获入 localStorage 并抹除地址栏、远程无凭据冷开走前端门页（配套鉴权修订：静态壳放开、只覆盖 REST/WS，见 [001](../001-architecture.md)）、Debug 页事件流（环形缓冲 200 + type 过滤、heartbeat 折叠计数、重连即清）、顶栏连接状态点；settings 页明确挪至 M2/M3

**验收**：浏览器开 `http://127.0.0.1:9527`，心跳事件在页面上滚动；改配置 PUT 后重启 daemon 仍生效；`--listen 0.0.0.0` 时非回环来源的无 token API/WS 请求返回 401（静态壳放开，远程冷开由前端门页引导）。

## M1.5 · 前端资源嵌入（发布形态，D19）

- [x] `vcpkg.json` 加入 `cmakerc`；CMake 选项 `MAAWEB_EMBED_FRONT`（默认 OFF；开启时 `front/dist` 残缺即 configure 报错）；`front_resources` OBJECT 库（`NAMESPACE maaweb_front`，显式 PIC）PRIVATE 链入 `MaaWebUI`，`MAAWEB_FRONT_EMBEDDED` 守卫源码双态编译；preset `vcpkg-embed`
- [x] http：嵌入 provider（`embedded_front`）与 MIME 表（`mime_types`）独立成文件，cmrc 细节不外泄；嵌入模式以 catch-all GET/HEAD 直读内存 FS（httplib mount 只认文件系统；注册序在 `/api` `/ws` 之后，HEAD 并入 get_handlers_ 一条注册覆盖），静态路径未命中时，无扩展名的路径回退到 `index.html`，带扩展名的路径返回 404；缺少 `index.html` 时仅关闭回退；缓存头 `assets/*` immutable、其余 no-cache
- [x] daemon：静态资源来源解析 `MAAWEB_FRONT_DIR`（env 逃生口；指向不存在即拒启，不做静默回落）> 嵌入 > 目录搜索链；启动日志打印生效来源
- [x] 清理：删除 vendor 的 `utils/CMakeRC.cmake`（改走 vcpkg，规则 6 无损）

**验收**：发布顺序 `pnpm build → cmake --preset vcpkg-embed → cmake --build build-embed` 产物单库自带页面；curl 冒烟 `GET /`（200 + no-cache）、`GET /assets/<hash>.js`（200 + immutable）、`GET /settings`（SPA fallback 200）、`GET /missing.js`（404）、`/api/unknown`（JSON 404）；`MAAWEB_FRONT_DIR` 指向不存在目录拒启、指向有效目录生效；未嵌入构建（`vcpkg` preset）行为不变，ctest 双构建全绿。

## M2 · MaaCoreAdapter

- [x] `MaaCoreAdapter` 与 Stub：模拟连接成功与失败、回放任务进度、提供 PNG 截图。Stub 与任务注册表共用 [core::kTaskTypes](../../../webui/include/core/task_contract.h) 列出的 20 个发布类型（含 `VideoRecognition`，不含 `Debug`）。接口语义见 [001](../001-architecture.md)。
- [x] Native：`CoreNative::load` 运行时加载动态库，解析 17 个必需符号，设置用户目录、加载资源并通过 `AsstCreateEx` 创建实例和注册回调。各步失败返回结构化错误，缺失符号集中报告。动态库保留至进程退出（D20）。
- [x] core 探测：`probe_core_bootstrap` 组装候选目录，`probe_core_dir` 检查平台库与 `resource/`。显式 `--core-dir` 失败拒启，自动探测或装载失败警告并降级，`--skip-core` 直接使用 Stub。`GET /api/status` 通过 `core_mode` 报告实际模式。
- [x] doctest：Stub 覆盖连接回调、选项与参数校验、按序执行、改参、停止、清队列、断开和截图。`MAAWEB_TEST_CORE_DIR` 启用真实 Native 安全子集，覆盖装载、版本、选项、任务校验和异步连接失败。真机连接与任务执行另行冒烟。
- [x] 前端连接页：填写 adb 路径、地址、触控模式和可选 extras，提交 `POST /api/connect` 后按 `call_id` 关联 WS `async_call`，连接成功后保存 `connection`。客户端类型由运行设置页维护，daemon 统一读取 `game.client_type`。

**验收**：Stub 走通前端连接流程。Linux Native 通过 `MaaFw` / `MaaLinuxControlUnit` 验证连接和 WS 任务事件。Windows 的模拟器复核见[现行里程碑](../002-mvp.md#native-真机待验不阻塞-m3)。

## M3 · 任务队列与执行（核心闭环）

- [x] `tasks/`：`GET /api/tasks/types` 提供任务描述符。字段表用于类型、枚举、范围及必填校验，未知参数透传；无字段表的类型使用原始 JSON。队列条目 `{type, enabled, params, name?}` 默认启用、参数默认为 `{}`，拒绝未知条目键，保留顺序、允许空队列和重复类型。校验错误定位到 `{index, field, reason}`。
- [x] `PUT /api/tasks` 持久化到配置（`GET/PUT /api/tasks` → `ConfigStore::apply_task_queue` 只替换槽位、保留未知字段、`.bak`+原子写；`PUT /api/config` 联动校验 `task_queue`，缺席兼容）；运行中新增热更新路径：结构变化（长度/type/enabled/name）一律 `409 task_structure_locked`，仅 params 变化对活动条目下发 `AsstSetTaskParams`（disabled/已完成仅落盘），响应带 `live_indices`
- [x] 运行中任务改参（对齐 WPF 边界：只改参数、不改结构）：`PUT /api/tasks/{index}/params` 整份替换 params；`start_task_queue` 保留 `{index,type,task_id}` 并登记到 `TaskRunTracker` 活动映射；`GET /api/status` 增 `active_tasks`；`/api/tasks/types` 增 `runtime_params_supported` / `runtime_editable` 元数据；`PUT /api/config` 的 `task_queue` 走同一结构锁定/热更新校验；CoreStub `set_task_params` 支持排队与运行中任务、完成后拒绝；`test_core_adapter`/`test_task_executor`/`test_event_normalizer`/`test_tasks` 补齐契约
- [x] `POST /api/start` 按序 `append_task` → `AsstStart`（队列编排；含失败收尾）；实现要点——`tasks/task_executor` 纯逻辑编排（前置 `running/!connected` 拒绝、跳过 disabled、保序、默认至少一个启用条目，`clear_tasks` 前置清残留；append/start 失败回滚，错误定位 `{index,type}` 原队列下标）；`app/daemon_app` 保留组合根与生命周期锁，串行化 start/stop/connect/put_tasks/status；端点解析/错误码映射拆至 `http/http_api_*`，共享队列校验与热更新拆至 `tasks/queue_control`；`202 {started:true}` + 稳定错误码；适配器新增 `clear_tasks`（空闲清队列、运行中拒绝；Native 透传 `AsstStop` 清 `m_tasks_list`，Stub 清 pending），`test_task_executor.cpp` 覆盖前置拒绝/顺序/disabled/回滚/重跑
- [x] 事件归一化：TaskChain*/SubTask* → WS 消息；日志卡片、任务链进度、AllTasksCompleted 汇总；实现要点——`bus/event_normalizer` + `tasks/task_run_tracker` 接入 drain 路径（回调线程仍只 `publish_raw` 无锁入队），所有归一化事件补 `ts`；`task_chain` 稳定 action + `duration_ms`/`error_kind`/extra 展平；`subtask` 仅用户可见日志卡片（`kind` + `level` + 结构化 `params` + `source`，精选六链 kind，未知 ExtraInfo 走 `core_event` 兜底保留 `details`，`SubTaskError` 精选/兜底，高频 `ProcessTask` 非精选与 `SubTaskStopped` 过滤不落盘）；`completed` 含 tracker 汇总 `{finished_tasks, duration_ms, chains[]}`，Stop 不伪造；`TaskRunTracker` 线程安全读模型填 `/api/status.current_chain`；WS 每连接队列按可丢性背压（`subtask`/`heartbeat` 淘汰最旧，状态帧永不静默丢，可靠帧塞满关闭慢连接）；Stub 六链回放对齐精选事件；`test_event_normalizer.cpp`/`test_ws_frame_queue.cpp` + 更新 bus/core 契约测试
- [x] `POST /api/stop`：运行中受理后返回 `202 {stopping:true}`，通过 WS `task_chain(stopped)` 与 `GET /api/status` 观察异步收敛。也可取消尚未启动任务的自动连接流程。
- [x] daemon 错误体 code 化：配置读写等错误统一返回稳定 `code` + 参数（连接接口已 code 化），前端按 code 出本地化文案（D21 顺延项；core 回调日志的 `Asst.*` 映射随事件归一化一并设计）；实现要点——REST 错误体统一为 `{error, params?}`（params 只放动态数据，人读/OS 详情仅进 daemon 日志）；`ConfigStore::ApplyResult` 增 `code`/`params`（`config_not_object` / `config_version_invalid {supported}` / `config_version_unsupported {version,supported}` / `config_listen_missing` / `config_listen_invalid` / `config_token_invalid` / `config_write_failed`；`apply_task_queue` 非数组 `invalid_task_queue` / 写盘 `config_write_failed`），启动拒启 `InitResult` 人读 detail 不变；REST 错误响应统一走 `http/http_reply`（`error_reply`/`invalid_entry_reply`/`queue_error_reply`，connect 去重复 helper），`http::set_json_error` 补可选 `params`；前端 `ApiError` 携带 `status`/`code`/`params`，新增 `lib/api/error-message.ts` 统一 `code → Message`（连接专属沿用 `Web.Connection.Error.*`，共享/配置/任务/HTTP 用 `Web.Error.*`，`invalid_task_entry.reason` 用 `Web.Error.TaskReason.*`，未知码/非 JSON/网络有兜底），连接页删本地映射；zh-cn/en-us 文案补齐（查 WPF 本地化无对应语义键，未强行复用）；doctest 覆盖 config/apply_task_queue 各分支 code+params 与写盘失败，curl 冒烟覆盖 `PUT /api/config` 各错误体
- [x] `GET /api/screenshot`：强制刷新后返回 `image/png`，禁止缓存。运行中允许截图；慢截图不持有 `runtime_mutex`，Native 在刷新与取图期间持有句柄共享锁。错误码和旧帧限制见 [001](../001-architecture.md)。
- [x] 前端：长草页支持队列编辑、参数表单、日志流、运行汇总与开始/停止。运行中锁定结构，按 `runtime_*` 开放热更新并显示 `live_indices` 反馈；WS 推送链状态，轮询和重连时拉取快照。实现见 [架构说明](../001-architecture.md)，验收记录见 [M3 前端冒烟](010-m3-frontend-wrapup.md)。
- [x] doctest：覆盖任务注册表、描述符、参数与队列校验、顺序、选区、跳过禁用条目、清空失败及追加或启动失败后的回滚。

**M3 验收通过**：Stub 已验证连接、六链编排与执行、实时日志、运行中改参、拒绝重复启动、停止和再次启动。Native 已验证连接、截图、`StartUp`、`Award`、`Fight 1-7`。

### Native 真机验证记录

- [x] 补验 `Mall`、`Infrast`、`Recruit`，跑通 `StartUp → Fight → Award → Mall → Infrast → Recruit` 全流程并核对日志与运行汇总。
- [x] 运行中 Stop 后确认当前链停止、`running` 收敛为 `false`、不发 `AllTasksCompleted`，再次启动无残留。发布库验证 Fight 停止，开发库验证 Depot 停止后同进程重新识别。
- [x] 反复启停 daemon，确认连接、队列执行状态无残留。重启后保留队列配置，连接和运行状态均为空闲，三类识别快照逐字节一致。

2026-12-31 · 六链使用发布目录内的 MaaWebUI（动态库搜索路径优先命中），未在当前开发库重复消耗理智。Linux 官服，MaaCore v6.24.0-beta.2，MaaFw / MaaLinuxControlUnit，1280×720。手动启动游戏，关闭自动拉起。Chromium 在 Fight 中途接入并刷新，恢复当前链，收到掉落卡和后续事件，最终六项均完成（8 分 08 秒）。核对了好友访问、信用购买、发电站 / 制造站 / 贸易站 / 宿舍换班和「快速复活」9 小时公招。制造站和贸易站各有一次等级识别回退，未逐站核实排班最优性。英文日志仍显示部分原始字段（`VisitLimited` 的 `exec_times`、`ProductOfFacility`），详见 [012](../012-subtask-log-parity.md) 的验收要求。

#### Native 补充验证

- [x] Copilot 真机执行（见 [016 P0](016-copilot-parity-p0.md)）。2027-01-01 首次尝试（官服演习模式，`~/maarel` core、MaaFw / MaaLinuxControlUnit、`os-ex-6.json`）已进入战斗，但保存 `debug/map` 调试图时因系统 `libjpeg.so.8` 插入 OpenCV 内嵌 libjpeg 符号而 SIGSEGV；已在 `CoreNative::load` 的 Linux `dlopen` 增加 `RTLD_DEEPBIND`。2027-01-02 05:05–05:06 重测通过：官服演习模式，`~/maarel` core v6.24.0-beta.2，MaaFw / MaaLinuxControlUnit（extras `control_unit=MaaLinuxControlUnit`、`screencap_method=1`、`input_method=1`、`wlr_socket_path=/run/user/1000/wayland-1`），开发库 `build/entry` + `front/dist`。`POST /api/copilot/upload` 上传 `os-ex-6.json` 返回受管文件与 `task_type=Copilot`；`POST /api/copilot` 一次运行，状态为 `run_source:"tool"`、`active_tasks=[]`、`current_chain=Copilot`。WS 依次收到 `copilot_action`：`SwitchSpeed` → `Deploy`（塔露拉）→ `SkillDaemon`；`BattleProcessTask` 正常保存 `debug/map/2027.01.02-05.05.35.608_act46side_ex06.jpeg`，未再崩溃；51.756 秒后收到 `task_chain(completed)` 与 `completed`（完成 1 项），截图确认为 OS-EX-6「行动结束」三星。本轮未另行复测真机手动停止（Stub 已覆盖停止流程）。
- [x] 用开发库复核六链，并核对两倍代理的掉落及完成事件（2027-01-01 15:10–15:23，`build/entry`：六链全部完成，Fight `series=2`、`times=4`，两轮 `stage_drops` 与 `fight_times` 完成事件正常）。Linux 如需设置 `LD_LIBRARY_PATH`，将 `build/webui`、`build/desktop` 放在 core 目录之前，核实实际加载路径。
- [x] 公招保留标签真机验证：2027-01-01 使用 `~/maarel` core（v6.24.0-beta.2）、MaaFw 官服与 `MaaLinuxControlUnit`，设置 `preserve_tags:["费用回复"]`。标签组合含「费用回复」时收到归一化 `recruit_preserved_tag`，该槽位未选择标签、未确认招募，界面保持可开始招募；随后下一槽位按 `times=1` 完成一次招募（招聘许可 1308→1307），任务正常完成。两次运行均复现保留分支。
- [x] 停机来源日志：已区分系统信号与 HTTP/调用方停机（`09b1bf7`），后续复现可直接归因。

### 后续功能

**长草页连接控制（2026-12-24）**

- [x] 未连接时按保存配置自动连接并启动队列快照。Stub 已验证成功启动、失败提示和取消后不启动。
- [x] 空闲时可从日志面板断开连接，下次启动自动重连。接口约束见[状态与启停](../001-architecture.md#状态与启停)。

**开始唤醒门控（2027-01-02，[026](026-task-form-gap-audit-closed.md) P1.4 关闭 / [013](013-task-settings-linkage-completed.md) S2）**

- [x] 专用开始唤醒表单：账号切换开关存于 `gui.startup.account_switch_enabled`，账号名随开关显隐并 trim；仅非 PC 且客户端为 `Official/Bilibili/txwy/YoStarKR` 可配置账号切换，PC 隐藏启动客户端并强制 `start_game_enabled=false`。
- [x] daemon 在队列/配置校验、单项热更新与启动派发共用 `TaskContext{client_type,pc_connection}` 清理/强制字段，剥离 `params` 中的 GUI 键；前端 `app-config` 快照随设置保存/连接持久化/页面聚焦刷新。doctest 覆盖规范化、API 上下文与执行门控；`pnpm check` 通过。

**未知任务类型降级（2027-01-02，[026](026-task-form-gap-audit-closed.md) P1.7 关闭）**

- [x] `UserDataUpdate` / `DepotMaintain` 等未登记类型不再让队列页整页不可用：读取已存队列、`PUT /api/tasks` 与 `PUT /api/config` 一律原样保留（仅做条目结构校验，不做类型级参数校验、不补默认值）并在响应 `unknown_entries` 上报；单项 `PUT /api/tasks/{index}/params` 仍以 `unknown_type` 拒绝。
- [x] `POST /api/start` 选区内含未登记类型即 `409 unknown_task_type {index,type}`（不触碰 core 队列，自动连接前即拒）；未选中或已禁用的未知条目不阻塞。
- [x] 前端队列页展示「不支持」徽标与提示，提供逐条/全部移除入口，参数面板只读并预览原始参数，开始前本地拦截。doctest 覆盖 Reject/Preserve、幂等、GET 降级、整份保存保留、单项改参拒绝与启动拒绝；Stub 冒烟验证 GET/PUT/单项/启动四条路径；`pnpm check` 通过。

**追加 · 工具箱布局与牛牛监控（2026-12-23）**：`/tools` 改为 sv-router 文件路由（`layout` + `{recruit,operbox,depot,gacha,peep,minigame}` 子路由，`/tools` 重定向 `/tools/peep`，Tab 顺序对齐 WPF `ToolboxView`，首版仅「牛牛监控」可用，其余为占位空态）；监控复用 `GET /api/screenshot` 前端拉帧（`apiFetchBlob` → `createImageBitmap` → canvas，按目标 FPS 1–60 调度并统计实际 FPS），未连接时按已保存 `connection` 自动 `POST /api/connect` 并等 WS `async_call` 定音，配置缺失给出去连接设置入口；停止、切换工具 Tab 或离开页面只中止拉帧，不停止任务、不断开设备；`error-message` 补 `screenshot_failed` 映射与中英文案。验证：`pnpm check` / `pnpm build`；Stub 下 Playwright 覆盖六 Tab 顺序、占位子路由、自动连接、FPS 更新、目标帧率持久化、停止不中止运行中任务、离页停止请求、缺配置引导与移动端无横向溢出（截图深链已滚动选中 Tab 入视区）。

**公招 Tag 词典资源接口（2026-12-29，[011](011-taskqueue-parity-completed.md) P2.0 / [014](014-resource-data-api.md)）**：`RecruitTagCatalog` 已接入 `GET /api/resources/recruit-tags`，契约见 [001 REST 表](../001-architecture.md)。Stub 冒烟覆盖客户端切换、文件损坏与恢复、无资源目录降级。

**理智作战（[011](011-taskqueue-parity-completed.md) P2.3）**

- [x] Stub 验证关卡与排班、时效药、临时碎石、材料与库存模式、保存回读、跳过日志和热更新。
- [x] Native 契约验证实际生成的 Fight 参数追加、改参与清空。
- [x] Native 真机指定 1-7 单次，禁用药剂与源石，验证选关、掉落和结束状态。三星结算，固源岩、代糖、基础作战记录各 1。官服查询旧版连战标记 `FightSeries-OldMethodFlag` 打印 ERR 后按新版逻辑执行。另测 1-7 两倍代理，游戏结算成功 2 次，理智减少 12。期间 daemon 收到来源未明的停机请求，未验证这次的掉落回调和完成事件。

**物品目录与仓库快照（[011](011-taskqueue-parity-completed.md) P2.0 / [017](017-toolbox-parity-completed.md)）**：

- [x] 2026-12-30 Stub 与 Native 均读到 502 种物品，含 496 种基础物品和 86 种掉落候选。Stub 返回的 502 张图标均与原 PNG 逐字节一致。doctest 覆盖索引变化、缺资源与非法图标；Chromium 验证中英文、窄屏、搜索、筛选、分页、详情和目标库存试算。
- [x] Stub 验证单次识别、队列互斥、自动连接取消、停止保留旧快照、重启恢复和客户端隔离。doctest 覆盖工具进度与热更隔离、无效结果、模板错误和写入失败。Native 契约验证空参数 `Depot` 追加，不启动识别。
- [x] Native 真机完成一次仓库识别并与游戏内库存比对。2026-12-31 发布库和当前开发库各识别 90 项，数量完全一致，抽查游戏截图中的 7 项均匹配。

**干员目录与头像（[011](011-taskqueue-parity-completed.md) P2.0 / [014](014-resource-data-api.md)）**：

- [x] 目录与头像遵循 [001](../001-architecture.md#干员目录与头像)，覆盖客户端切换、资源变化、同名形态、缺图及无资源降级。2026-12-30 Stub 与 Native 均读取到 443 条记录，Stub 下 442 张 PNG 与原文件逐字节一致，医疗阿米娅缺图。
- [x] Chromium 验证 Debug 页五语言搜索、筛选、分页、详情、缺图占位、刷新恢复、中英界面、窄屏和事件流连续收集。已验证浏览器携带 Bearer，另用本机不同来源地址验证两个端点的 401/200 分支。

**自动公招（[011](011-taskqueue-parity-completed.md) P2.1，含 P2.0 Recruit 对账和 P2.5 偏好缓存）**：

- [x] 新建默认值、星级确认与时间、三星许可、两类 Tag 多选及旧值兼容，保存回读、切换语言、无词典降级通过。
- [x] 关闭再开启可跨刷新恢复，复制后独立；整队、单条改参、配置保存与热更新验证 `gui` 不下发。Native 契约测试覆盖未连接时追加 Recruit 和 `set_task_params`。
- [x] 加急许可改为仅本轮生效（2027-01-02，[026](026-task-form-gap-audit-closed.md) P1.3 关闭）：旧 `params.expedite` 规范化移除，前端会话级一次性勾选经 `POST /api/start` 按选区注入，`active_tasks[].expedite_once` 回显，自动连接/热更新/回滚保持本轮值且不写回配置。

## M4 · desktop 壳与 Copilot 已完成项

- [x] entry 双模式：默认探测并复用已有 daemon；无服务时后台启动自身 `--no-gui`，轮询就绪后开窗。`--no-gui` 直接在本进程运行 daemon。
- [x] 生命周期联动：壳正常退出时只对本次自启的 daemon 调用 `POST /api/shutdown` 并等待退出；已有 daemon 不受影响。强杀壳后 daemon 继续运行，重新开壳可复用。
- [x] desktop：`run_shell` 校验 URL 和窗口尺寸，创建 zserge-webview 窗口；支持 `MAAWEB_DEVTOOLS=1`。
- [x] Windows/Linux SDL3 托盘、启停与显隐、可选关窗常驻和 PID 条件停机，见 [024](024-sdl3-tray.md)。
- [x] Windows 实机及三文件发布包验收，见 [024](024-sdl3-tray.md)。
- [x] Copilot P0 后端：上传、校验、原子落盘、三类单作业执行、自动连接、停止和动作日志。Stub HTTP/WS 冒烟与 Native 离线追加测试已通过，见 [016](016-copilot-parity-p0.md)。
- [x] Copilot P0 前端：作业粘贴和文件导入、预览、执行与停止、日志和错误展示。浏览器与 Stub 联调结果见 [016](016-copilot-parity-p0.md)。
- [x] Copilot 真机验收：2027-01-02 官服演习模式完成自然结束，见 [Native 补充验证](#native-补充验证)。
- [x] Linux 桌面冒烟（GNOME Wayland 与 Xvfb/Openbox，详见 024）
