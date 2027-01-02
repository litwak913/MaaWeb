# 026 · 任务表单已关闭问题与对齐摘要

> 归档自 [2027-01-02 任务表单缺口审计](../026-task-form-gap-audit.md)。以下“现状”和行号记录修复前的行为，各项结果见对应的“处置”。其他 P1、P2 和 P3 缺口仍在原审计中跟踪。

## 已关闭的 P1 问题

### P1.1 Infrast 周排班不生效

- 现状：`gui.infrast.use_weekly_schedule` / `weekly_schedule` 仅存储；`infrast-form.svelte:307-328` 明示「暂未在启动时生效」；`task_executor.cpp:102-149` 只有 Fight 的周计划跳过分支，没有 Infrast 跳过与 `Infrast.SkippedWeeklySchedule` 日志。
- 上游：`InfrastTaskUserControlModel.cs:363-397,736-740`；`Res/Localizations/zh-cn.xaml:1446`。
- MaaWeb 依据：`front/src/lib/api/types.ts:144-155`、`front/src/lib/tasks/infrast-params.ts`、`webui/src/tasks/task_queue.cpp:142-160`、`webui/src/tasks/task_executor.cpp:102-149`。
- 验收方向：启动/单次/从此处运行均遵守周计划，按客户端游戏日判断，跳过原因写入日志；条目状态映射沿用原队列下标。
- **处置（2027-01-02，已关闭）** [M5.1](../002-mvp.md) 已通过 `EntryDecision` 统一基建与理智作战的周排班判断。基建按客户端时间 04:00 换日，跳过时保留原下标并发布 `infrast_skipped_weekly_schedule`，预览返回下一次命中的换日时刻。运行中锁定活动条目的排班开关和星期数组。
- **验证** [决策测试](../../../webui/tests/test_entry_decision.cpp)覆盖跨区服、换日边界、缺省全选与空数组。[启动测试](../../../webui/tests/test_start_coordinator.cpp)覆盖三种入口、直接启动、自动连接和跳过项缺失方案文件。Stub 浏览器冒烟确认浏览器与游戏历星期不同时按游戏历跳过，中英文日志均显示原队列位置。
- **Native 冒烟** Linux 加载 MaaCore v6.24.0，在日服配置下用空星期数组分别测试整队、单次和从此处运行。三次预览均为全部跳过，启动均返回 `409 no_runnable_tasks`，各记录一次跳过事件，未连接设备或改写配置。

### P1.2 Infrast 自定义方案时间轮换不可靠

- 现状：`resolveAutoPlans()` 在方案目录未加载/不可用时直接返回 `false`（`front/src/lib/tasks/infrast-params.ts:388-406`）；目录只在 `infrast-plan-field.svelte:45-47` 挂载时异步加载。若当前选中条目不是 Custom 模式或未等目录加载即点 Start，旧的 `plan_index` 会直接启动，预检也跳过 `filename`/`plan_index` 校验。
- 附带问题：用浏览器本地时钟解析 `period`（远程访问时区可能不同）；保存/启动前把 `plan_auto` 提前改写为具体 `plan_index` 且可能让配置变 dirty；界面 `matchingPlanIndex(..., new Date())` 非响应式、无每分钟刷新；原始 JSON 修改 `filename` 后未清理 `gui.infrast.plan_auto`。
- 上游：`InfrastTaskUserControlModel.cs:627-639,768-789`（序列化时用 daemon 本地时间实时解析），`TaskQueueViewModel.cs:929`（每分钟刷新显示），`InfrastTask.cs:138-141`（默认 `-1`）。
- MaaWeb 依据：`infrast-plan-field.svelte:64,89-93`、`front/src/lib/api/infrast-plans.svelte.ts:14-31`、`front/src/lib/api/tasks.svelte.ts:830-831,839-840,949-960`、`webui/src/http/http_api_control.cpp:214-227`。
- 验收方向：daemon 侧解析时间轮换（或确保加载/预检不依赖前端懒加载），界面定时刷新显示，原始 JSON 修改方案时同步清理相关状态。
- **处置（2027-01-02，已关闭）** [M5.1](../002-mvp.md) 已将自动选班迁至 daemon。周排班通过后按本机墙钟解析时段，未命中时告警并执行首项。运行中冻结选择。表单按分钟刷新已保存方案的预览，原始 JSON 切换文件会清除旧的自动选班偏好。
- **验证** [决策测试](../../../webui/tests/test_entry_decision.cpp)和[启动测试](../../../webui/tests/test_start_coordinator.cpp)覆盖闭区间、重叠时段、次日起点、旧下标、自动连接、热更新与回滚。Stub 浏览器冒烟使用加德满都服务器与洛杉矶浏览器，确认三模式显隐、分钟刷新、回落日志、切换文件和启动无额外写入。英文移动端验证了跨午夜导入错误提示。
- **收尾复验** 自定义模式的 JSON 数值 `10000.0` 与 `10000` 均校验文件并按时段选班。浏览器已有目录快照且禁用项文件丢失，或浏览器无法加载目录和预览时，已保存的启用项均能启动。另以 `America/New_York` 核对 2027 年夏令时切换，下一起点会跳过春季不存在的 02:30，也能再次命中秋季重复的 01:30。
- **Native 验证** Linux 上 MaaCore v6.24.0 的六份内置方案均无时段，预览均回落首项。[Native 测试](../../../webui/tests/test_infrast_plans.cpp)在内置方案的临时副本上为第二班添加全天时段，验证自动选班后追加和改参。未连接设备或启动游戏任务。

### P1.3 Recruit 加急许可语义与上游相反

- 现状：MaaWeb `params.expedite` 是持久化布尔值，开启后每次启动都生效；tooltip 已改写为「每次执行都会尝试使用加急许可，直到手动关闭」。
- 上游：`UseExpedited` 为 `[JsonIgnore] bool?`，勾选时设为 `null`（仅本轮有效），运行结束/下次定时启动前 `ResetRecruitVariables` 复位为 `false`，不写入配置（`RecruitTask.cs:35-36`、`RecruitTaskUserControlModel.cs:143-159,333`、`AsstProxy.cs:1689`、`Res/Localizations/zh-cn.xaml:1522-1524`）。
- MaaWeb 依据：`front/src/lib/tasks/recruit-params.ts:9-28`、`webui/src/tasks/task_registry.cpp:159`、`front/src/lib/i18n/locales/zh-cn.ts:281-282`、`en-us.ts:300-301`。
- 影响：会持续消耗加急许可，与上游「仅生效一次」语义相反；需决定是恢复一次性语义（借助任务级 gui/运行时状态），还是在 [011](../011-taskqueue-parity.md) 明确登记为有意取舍并修正文案。
- **处置（2027-01-02，已关闭）**：恢复一次性语义——`params.expedite` 从 descriptor 移除并在规范化时丢弃旧持久化值；前端表单改为会话级一次性开关（`Recruit.AutoUseExpedited*` 与 tooltip 复用 WPF 原文），`POST /api/start` 通过 `recruit_expedite_once:[{index,entry}]` 按选区校验并注入，自动连接沿用同一选区快照，`/api/status.active_tasks[]` 带 `expedite_once:true`，运行中热更新与回滚继续携带本轮值；不写回配置，刷新/重载或下一轮复位。`expedite_times` 序列化差异仍在 P2.2 跟踪。

### P1.4 StartUp 未按客户端类型/连接模式门控

- 现状：任何客户端（含 EN/JP）和 PC 连接下都显示并允许发送 `account_name`、`start_game_enabled`。
- 上游：仅非 PC 且客户端为 `Official/Bilibili/Txwy/KR` 时显示/序列化账号名；PC 下隐藏「启动客户端」并强制 `StartGame=false`（`StartUpTaskUserControl.xaml:23-32,68`、`StartUpTaskUserControlModel.cs:45-53,110-121`、`GameSettingsUserControlModel.cs:47-58`）。
- MaaWeb 依据：`webui/src/tasks/task_registry.cpp:77-82,294-398`、`front/src/lib/tasks/param-layout.ts:164-347`。
- 关联：[013 S2](013-task-settings-linkage-completed.md) 仍未完成；`account_name` 在 PC/不支持客户端下需清空，`AccountSwitchEnabled` 等 GUI 键需从 params 剥离。
- **处置（2027-01-02，已关闭）**：StartUp 表单改为专用 `startup-form.svelte`——账号切换开关存于条目级 `gui.startup.account_switch_enabled`（缺省按 `account_name` 非空迁移，对齐 WPF），输入框随开关显隐并补齐 `Connection.AccountSwitch.Tip`；非 PC 且客户端为 `Official/Bilibili/txwy/YoStarKR` 才显示账号切换，PC 隐藏启动客户端并提示，前端从全局 `game.client_type` / `connection.config` 快照取数并在设置保存、连接持久化、任务页聚焦时刷新。daemon 规范化与派发均按 `TaskContext{client_type,pc_connection}` 执行：`account_name` trim，PC/不支持客户端清空，开关关闭不发；PC 强制 `start_game_enabled=false`；`params` 中的 `AccountSwitchEnabled` / `account_switch_enabled` / `gui` 剥离；队列/配置读写、单项热更新与自动连接共用同一上下文。手动「立即切换」入口与运行中锁定差异保留在 P2.7。

### P1.6 Mall / Award 任务级每日/月度执行记录缺失

- 现状：已有记录可门控启动和预览，实际完成事件尚未写回，重复启动可能再次执行同一子项。
- 上游依据见 `MallTask.cs:50,70,100-134`、`MallTaskUserControlModel.cs:240-242`、`AsstProxy.cs:2357-2382`、`AwardTask.cs:63-133`、`AwardTaskUserControlModel.cs:137-159,194-229,239-334` 与 `AsstAwardTask.cs:73-104`。
- **处置（2027-01-02，已关闭）** [M5.2](../002-mvp.md) 已按客户端游戏历记录信用作战、访友和三家商店兑换。凭证不足和黄票余额识别失败只显示告警。启动与预览等待已接收的写回。复制和导入清空记录，其中 Mall 复制清空是与上游的有意差异。剩余表单和月度跳过日志归 [026 P2.4 / P2.5](../026-task-form-gap-audit.md)。
- **验证** [写回测试](../../../webui/tests/test_record_writer.cpp)、[保存测试](../../../webui/tests/test_tasks.cpp)和[启动测试](../../../webui/tests/test_start_coordinator.cpp)覆盖换日、跨月、并发保存和旧目标失效。Stub 重启后仍按记录门控，Chromium 中英文日志均通过冒烟。真实游戏回调待真机复核。

### P1.7 未知任务类型导致整个队列页加载失败

- 现状：配置含有 MaaWeb 未注册的 `UserDataUpdate` / `DepotMaintain` 时，`GET /api/tasks` 经 `normalized_current_queue` 校验失败返回 500；前端 `loadQueue` 捕获后 `loaded` 保持 false，队列页停在加载态，无降级/提示。
- 上游：这些类型是 WPF 正常任务，配置文件中必然出现。
- MaaWeb 依据：`webui/src/tasks/task_queue.cpp:99-103`、`front/src/lib/api/tasks.svelte.ts:639-661`、`front/src/lib/components/tasks/queue-list.svelte:217-218`。
- 验收方向：至少提供可恢复提示（展示/移除未知条目）而非整页不可用；与 WPF 配置导入/迁移策略一并确定。
- **处置（2027-01-02，已关闭）**：导入/迁移策略定为「原样保留、只读展示、显式移除」，daemon 不再因未知类型拒绝整份队列。
  - 后端：`validate_task_entry` / `validate_task_queue` 新增 `UnknownTaskType{Reject, Preserve}`（默认 `Reject`）；`Preserve` 下未知类型只做条目结构校验（`type` 非空字符串、`enabled` 布尔、`params` 对象、`name` 字符串、`gui` 对象、未知条目键仍拒），不做类型级参数校验、不补默认值、`name` 不 trim，结果原样保留并按 `unknown_entries` 上报。`normalized_current_queue`（`GET /api/tasks`、`POST /api/start`、运行中改参读已存队列）与 `PUT /api/tasks`、`PUT /api/config` 全部改走 `Preserve`，响应新增 `unknown_entries:[{index,type}]`；单项 `PUT /api/tasks/{index}/params` 保持 `Reject`（`400 invalid_task_entry {field:type, reason:unknown_type}`）。
  - 运行：`validate_start_selection` 选区内含未知类型即拒绝启动，新增 `StartQueueError::UnknownTaskType` → `409 unknown_task_type {index,type}`（不触碰 core 队列，自动连接前即拒）；未选中或已禁用的未知条目不阻塞。
  - 前端：`tasksSession.unsupportedTypes` 取自 `unknown_entries`（不靠描述符缺席猜测）；队列页顶部 Alert + 「移除全部」，条目行「不支持」徽标并禁用单次/从此处运行与复制，参数面板改为只读说明 + 原始参数预览 + 「移除该条目」；开始前本地拦截并 toast；仍可勾选/取消勾选、排序、重命名与保存（未知条目随之原样回传）。
  - 契约与测试：[001](../001-architecture.md) 已补 `unknown_entries` / `unknown_task_type` 与未登记类型条款；`test_tasks.cpp`（Reject/Preserve、幂等、GET 降级、整份保存保留、单项改参拒绝）、`test_task_executor.cpp`（选区拒绝与禁用不阻塞）、`test_config.cpp`（整份配置保留）已覆盖。

## 已确认对齐的关键项（摘要）

- **Fight**：关卡目录/活动状态接入、备选关卡与周计划跳过、临期药与 48h 公式、指定掉落与目标库存跳过、剿灭/自定义关卡、源石一次性确认、常规/高级分区与原始 JSON 逃生口。
- **Recruit**：星级/时间/策略/两类 Tag 多选与词典、GUI 偏好缓存、`server` 派生、基础序列化键与默认值、运行中可热更标记。
- **Infrast**：三模式显隐与联动、方案目录/导入/逻辑 ID、房间表投影与顺序、菲亚梅塔三槽位（除压缩数组问题外）、跨设施组合、游戏日周排班、按服务器时间自动选班、默认值补齐与 tooltip、运行中锁定。
- **Mall/Award**：现有基础字段键名/默认值、常规/高级分组、Mall 购物/信用作战禁用联动、现有 tooltip、Award 基础 7 字段与 core 对齐。
- **Roguelike**：descriptor 已覆盖当前 WPF 发送的全部直接 core 键、主题/难度上限表、模式候选主体、主要显隐规则、常规/高级分区、后端通用类型/枚举/范围校验基础。
- **StartUp/CloseDown/SwitchTheme**：`client_type` 派生注入与剥离、StartUp 唯一性、SwitchTheme 主题列表与运行中锁定、CloseDown 客户端派生。
