# 026 · 一键长草任务表单缺口审计（2027-01-02）

> 基准：上游 `MaaAssistantArknights` HEAD `11b8e773f0`（`src/MaaWpfGui` 的 `Views/UserControl/TaskQueue/*`、`Views/UI/TaskQueueView.xaml`、`ViewModels/UserControl/TaskQueue/*`、`ViewModels/UI/TaskQueueViewModel.cs`、`Configuration/Single/MaaTask/*`、`Models/AsstTasks/*`、`Main/AsstProxy.cs`）。
> 现状：MaaWeb `front/src/lib/components/tasks/*`、`front/src/lib/tasks/*`、`front/src/lib/api/tasks.svelte.ts`、`webui/src/tasks/task_registry.cpp`、`webui/src/tasks/task_queue.cpp`、`webui/src/tasks/task_executor.cpp`。
> 关联：[一键长草页对齐计划](011-taskqueue-parity.md)、[任务配置与设置联动](013-task-settings-linkage.md)、[全局设置](018-global-settings-parity.md)、[资源接口（二）](023-resource-data-api-parity.md)、[日志展示](012-subtask-log-parity.md)、[工具箱](017-toolbox-parity.md)、[架构说明](001-architecture.md)、[统一日程内核](027-schedule-kernel.md)。
> 本文是 2026 年底至 2027-01-02 实现的逐表单对照审计快照，不改变 [011](011-taskqueue-parity.md) 的优先级裁决；[011](011-taskqueue-parity.md) 已记录为有意取舍的项在此标注「取舍」，其余均为当前代码真实缺口。本文只记录现状与建议排序，落地前仍按 [002](002-mvp.md) 流程移入里程碑并补验收标准。
> **覆盖说明（2027-01-02）**：P1.1 / P1.2 / P1.6 由 [027](027-schedule-kernel.md) 统一覆盖（基建周排班生效、方案时段改由 daemon 按本机墙钟解析、Mall 每日与 Award 月度执行记录），落地后这三条改为已关闭；P1.2 的「取舍说明」已随 [023](023-resource-data-api-parity.md) 契约重开而失效（见 [000](000-overview.md) D27）。P1.3（Recruit 加急许可语义）、P1.4（StartUp 客户端/PC 门控）与 P1.7（未知任务类型加载降级）已于 2027-01-02 修复并关闭。

## 总览

| 任务类型 / 入口 | 当前状态 | 主要缺口 | 建议优先级 |
| --- | --- | --- | --- |
| Fight 理智作战 | 主体完整 | 第三方上报全局化、运行中锁定矩阵、目标库存同轮更新、部分联动/默认值/文案 | P2 |
| Recruit 自动公招 | 主体完整（加急许可已一次性化） | 上报全局化、`expedite_times` 序列化、范围校验 | P2 |
| Infrast 基建换班 | 表单完整 | 周排班不生效、方案时间轮换可靠性、完成后自动轮换、菲亚梅塔槽位左移、gui 无后端校验 | **P1** |
| Mall 信用交易所 | 基础字段 | 「仅一次/天」开关与记录、优先/黑名单默认值、编队 0–4 下拉、客户端默认黑名单、跨 Fight 联动 | P1/P2 |
| Award 领取奖励 | 基础 7 项 | 凭证交易所月度兑换整套缺失、`recruit` 标签错误、危险选项确认、月度记录回写 | P2 |
| Roguelike 肉鸽 | 仅 descriptor 级 | 开局干员 1/2/3 号位、分队/职业组/收藏品/密文板/黑流结构化表单、条件序列化与默认值 | P1/P2 |
| StartUp 开始唤醒 | 表单/门控完整 | 手动「立即切换」入口、运行中编辑性与上游差异 | P2 |
| CloseDown 关闭游戏 | 已注册、仅原始 JSON | 无字段却展示原始 JSON；应由后处理/定时触发 | P3 |
| SwitchTheme 更换主题 | 对齐 | 无实质字段缺口 | — |
| Custom 自定任务 | 已注册、仅原始 JSON | 无 debug 入口与专用表单、`task_names`/`sequential`/`params` 无校验 | P3（工具箱前置 P2） |
| OperProgress 干员培养 | 已注册、仅原始 JSON | 已在添加菜单暴露但无表单/schema/校验/完成回写/文案 | P2（最小校验）/P3（完整编辑器） |
| UserDataUpdate 更新数据 | **未注册**（原样保留、只读展示） | 完全不可用；队列页可降级展示并移除（P1.7 已关闭） | P3（兼容修复已完成） |
| DepotMaintain 仓库补给 | **未注册**（原样保留、只读展示） | 完全不可用；需一条目展开多条 core 任务；队列页可降级展示并移除（P1.7 已关闭） | P3（兼容修复已完成） |
| PostAction 后处理 | **整套缺失** | 配置、面板、执行链全无；注意实际持久化为 `Gui.PostActions` 位标志 | P3 |

## P1 · 行为正确性与不可用问题

### P1.1 Infrast 周排班不生效

- 现状：`gui.infrast.use_weekly_schedule` / `weekly_schedule` 仅存储；`infrast-form.svelte:307-328` 明示「暂未在启动时生效」；`task_executor.cpp:102-149` 只有 Fight 的周计划跳过分支，没有 Infrast 跳过与 `Infrast.SkippedWeeklySchedule` 日志。
- 上游：`InfrastTaskUserControlModel.cs:363-397,736-740`；`Res/Localizations/zh-cn.xaml:1446`。
- MaaWeb 依据：`front/src/lib/api/types.ts:144-155`、`front/src/lib/tasks/infrast-params.ts`、`webui/src/tasks/task_queue.cpp:142-160`、`webui/src/tasks/task_executor.cpp:102-149`。
- 验收方向：启动/单次/从此处运行均遵守周计划，按客户端游戏日判断，跳过原因写入日志；条目状态映射沿用原队列下标。
- **处置（2027-01-02）**：由 [027](027-schedule-kernel.md) P1 覆盖——`EntryDecision` 整条 skip、`normalize_infrast_gui` 后端校验、`infrast_skipped_weekly_schedule` 日志，并移除界面「暂未生效」提示；落地后本条关闭。

### P1.2 Infrast 自定义方案时间轮换不可靠

- 现状：`resolveAutoPlans()` 在方案目录未加载/不可用时直接返回 `false`（`front/src/lib/tasks/infrast-params.ts:388-406`）；目录只在 `infrast-plan-field.svelte:45-47` 挂载时异步加载。若当前选中条目不是 Custom 模式或未等目录加载即点 Start，旧的 `plan_index` 会直接启动，预检也跳过 `filename`/`plan_index` 校验。
- 附带问题：用浏览器本地时钟解析 `period`（远程访问时区可能不同）；保存/启动前把 `plan_auto` 提前改写为具体 `plan_index` 且可能让配置变 dirty；界面 `matchingPlanIndex(..., new Date())` 非响应式、无每分钟刷新；原始 JSON 修改 `filename` 后未清理 `gui.infrast.plan_auto`。
- 上游：`InfrastTaskUserControlModel.cs:627-639,768-789`（序列化时用 daemon 本地时间实时解析），`TaskQueueViewModel.cs:929`（每分钟刷新显示），`InfrastTask.cs:138-141`（默认 `-1`）。
- MaaWeb 依据：`infrast-plan-field.svelte:64,89-93`、`front/src/lib/api/infrast-plans.svelte.ts:14-31`、`front/src/lib/api/tasks.svelte.ts:830-831,839-840,949-960`、`webui/src/http/http_api_control.cpp:214-227`。
- 验收方向：daemon 侧解析时间轮换（或确保加载/预检不依赖前端懒加载），界面定时刷新显示，原始 JSON 修改方案时同步清理相关状态。
- 取舍说明：[023](023-resource-data-api-parity.md) 曾决定 daemon 不实现 `-1`、由前端解析；**该契约已于 2027-01-02 重开**（[000](000-overview.md) D27）。
- **处置（2027-01-02）**：由 [027](027-schedule-kernel.md) P1 覆盖——`gui.infrast.plan_auto` 改由 daemon 按本机墙钟解析 `period`（`plan_auto` 优先于已写死的 `params.plan_index`），前端删除保存/启动前的 `resolveAutoPlans` 写回与浏览器时钟解析，界面改用预览的 `wall` / `note` / `next_change_at`；跨午夜区间（`start > end`）在校验时报错。落地后本条关闭。

### P1.3 Recruit 加急许可语义与上游相反

- 现状：MaaWeb `params.expedite` 是持久化布尔值，开启后每次启动都生效；tooltip 已改写为「每次执行都会尝试使用加急许可，直到手动关闭」。
- 上游：`UseExpedited` 为 `[JsonIgnore] bool?`，勾选时设为 `null`（仅本轮有效），运行结束/下次定时启动前 `ResetRecruitVariables` 复位为 `false`，不写入配置（`RecruitTask.cs:35-36`、`RecruitTaskUserControlModel.cs:143-159,333`、`AsstProxy.cs:1689`、`Res/Localizations/zh-cn.xaml:1522-1524`）。
- MaaWeb 依据：`front/src/lib/tasks/recruit-params.ts:9-28`、`webui/src/tasks/task_registry.cpp:159`、`front/src/lib/i18n/locales/zh-cn.ts:281-282`、`en-us.ts:300-301`。
- 影响：会持续消耗加急许可，与上游「仅生效一次」语义相反；需决定是恢复一次性语义（借助任务级 gui/运行时状态），还是在 [011](011-taskqueue-parity.md) 明确登记为有意取舍并修正文案。
- **处置（2027-01-02，已关闭）**：恢复一次性语义——`params.expedite` 从 descriptor 移除并在规范化时丢弃旧持久化值；前端表单改为会话级一次性开关（`Recruit.AutoUseExpedited*` 与 tooltip 复用 WPF 原文），`POST /api/start` 通过 `recruit_expedite_once:[{index,entry}]` 按选区校验并注入，自动连接沿用同一选区快照，`/api/status.active_tasks[]` 带 `expedite_once:true`，运行中热更新与回滚继续携带本轮值；不写回配置，刷新/重载或下一轮复位。`expedite_times` 序列化差异仍在 P2.2 跟踪。

### P1.4 StartUp 未按客户端类型/连接模式门控

- 现状：任何客户端（含 EN/JP）和 PC 连接下都显示并允许发送 `account_name`、`start_game_enabled`。
- 上游：仅非 PC 且客户端为 `Official/Bilibili/Txwy/KR` 时显示/序列化账号名；PC 下隐藏「启动客户端」并强制 `StartGame=false`（`StartUpTaskUserControl.xaml:23-32,68`、`StartUpTaskUserControlModel.cs:45-53,110-121`、`GameSettingsUserControlModel.cs:47-58`）。
- MaaWeb 依据：`webui/src/tasks/task_registry.cpp:77-82,294-398`、`front/src/lib/tasks/param-layout.ts:164-347`。
- 关联：[013 S2](013-task-settings-linkage.md) 仍未完成；`account_name` 在 PC/不支持客户端下需清空，`AccountSwitchEnabled` 等 GUI 键需从 params 剥离。
- **处置（2027-01-02，已关闭）**：StartUp 表单改为专用 `startup-form.svelte`——账号切换开关存于条目级 `gui.startup.account_switch_enabled`（缺省按 `account_name` 非空迁移，对齐 WPF），输入框随开关显隐并补齐 `Connection.AccountSwitch.Tip`；非 PC 且客户端为 `Official/Bilibili/txwy/YoStarKR` 才显示账号切换，PC 隐藏启动客户端并提示，前端从全局 `game.client_type` / `connection.config` 快照取数并在设置保存、连接持久化、任务页聚焦时刷新。daemon 规范化与派发均按 `TaskContext{client_type,pc_connection}` 执行：`account_name` trim，PC/不支持客户端清空，开关关闭不发；PC 强制 `start_game_enabled=false`；`params` 中的 `AccountSwitchEnabled` / `account_switch_enabled` / `gui` 剥离；队列/配置读写、单项热更新与自动连接共用同一上下文。手动「立即切换」入口与运行中锁定差异保留在 P2.7。

### P1.5 Roguelike 开局干员结构化表单缺失

- 现状：仍暴露旧版 `core_char` 字符串、顶层 `use_support` 与裸 JSON `core_char_list`；无 1/2/3 号位、候选搜索、头像、逐位支援开关、别名规范化，也无 `UseAdditionalStartingOpers` 与 `gui.roguelike` 状态。
- 上游：`RoguelikeTaskUserControl.xaml:118-245`、`RoguelikeTaskUserControlModel.cs:521-578,776-780,1699-1737`、`AsstRoguelikeTask.cs:346-356`、`RoguelikeStartingOpersConverter.cs:22-73`、`RoguelikeTask.cs:79-84`。
- MaaWeb 依据：`webui/src/tasks/task_registry.cpp:184-186`、`front/src/lib/components/tasks/param-json-field.svelte:87-96`、`front/src/lib/api/types.ts:288-295`。
- 关联：干员候选依赖 [023](023-resource-data-api-parity.md) 的肉鸽主题/开局候选聚合接口。

### P1.6 Mall / Award 任务级每日/月度执行记录缺失

- 现状：没有 `CreditFightLastTime` / `VisitFriendsLastTime` 与 `Green/Yellow/RedTicketStoreLastDate` 的存储、回写、跨日/当月跳过判断、复制清空（`ClearTaskData`）；`TaskEntry.gui` 仅支持 fight/recruit/infrast。
- 上游：
  - Mall：`MallTask.cs:50,70,100-134`、`MallTaskUserControlModel.cs:240-242`、`AsstProxy.cs:2357-2382`。
  - Award：`AwardTask.cs:63-133`、`AwardTaskUserControlModel.cs:137-159,194-229,239-334`、`AsstAwardTask.cs:73-104`。
- MaaWeb 依据：`front/src/lib/api/types.ts:294`、`webui/src/tasks/task_queue.cpp:32-75,142-161`、`webui/src/tasks/event_normalizer.cpp:222-274,479-522`、`front/src/lib/api/tasks.svelte.ts:374-397`。
- 影响：Mall 信用作战每次启动都会重新执行；Award 月度兑换即使补了字段也会每月重复花凭证。需按 [011 P2.5](011-taskqueue-parity.md#p25-任务级-gui-状态与执行记录cleartaskdata) 统一设计 `gui.mall` / `gui.award`、回写、并发与复制语义。
- **处置（2027-01-02）**：由 [027](027-schedule-kernel.md) P2 覆盖——记录存游戏历键 + `client_type`、daemon 独占写、复制/导入清空、事件写回（Mall 复用已有 `credit_fight_completed` / `visit_completed`，Award 需新增 `Monthly*Completed` 归一化）；与上游的差异是上游 Mall 无 `ClearTaskData`（复制继承「今天已完成」）而本项目复制即清空。落地后本条关闭。

### P1.7 未知任务类型导致整个队列页加载失败

- 现状：配置含有 MaaWeb 未注册的 `UserDataUpdate` / `DepotMaintain` 时，`GET /api/tasks` 经 `normalized_current_queue` 校验失败返回 500；前端 `loadQueue` 捕获后 `loaded` 保持 false，队列页停在加载态，无降级/提示。
- 上游：这些类型是 WPF 正常任务，配置文件中必然出现。
- MaaWeb 依据：`webui/src/tasks/task_queue.cpp:99-103`、`front/src/lib/api/tasks.svelte.ts:639-661`、`front/src/lib/components/tasks/queue-list.svelte:217-218`。
- 验收方向：至少提供可恢复提示（展示/移除未知条目）而非整页不可用；与 WPF 配置导入/迁移策略一并确定。
- **处置（2027-01-02，已关闭）**：导入/迁移策略定为「原样保留、只读展示、显式移除」，daemon 不再因未知类型拒绝整份队列。
  - 后端：`validate_task_entry` / `validate_task_queue` 新增 `UnknownTaskType{Reject, Preserve}`（默认 `Reject`）；`Preserve` 下未知类型只做条目结构校验（`type` 非空字符串、`enabled` 布尔、`params` 对象、`name` 字符串、`gui` 对象、未知条目键仍拒），不做类型级参数校验、不补默认值、`name` 不 trim，结果原样保留并按 `unknown_entries` 上报。`normalized_current_queue`（`GET /api/tasks`、`POST /api/start`、运行中改参读已存队列）与 `PUT /api/tasks`、`PUT /api/config` 全部改走 `Preserve`，响应新增 `unknown_entries:[{index,type}]`；单项 `PUT /api/tasks/{index}/params` 保持 `Reject`（`400 invalid_task_entry {field:type, reason:unknown_type}`）。
  - 运行：`validate_start_selection` 选区内含未知类型即拒绝启动，新增 `StartQueueError::UnknownTaskType` → `409 unknown_task_type {index,type}`（不触碰 core 队列，自动连接前即拒）；未选中或已禁用的未知条目不阻塞。
  - 前端：`tasksSession.unsupportedTypes` 取自 `unknown_entries`（不靠描述符缺席猜测）；队列页顶部 Alert + 「移除全部」，条目行「不支持」徽标并禁用单次/从此处运行与复制，参数面板改为只读说明 + 原始参数预览 + 「移除该条目」；开始前本地拦截并 toast；仍可勾选/取消勾选、排序、重命名与保存（未知条目随之原样回传）。
  - 契约与测试：[001](001-architecture.md) 已补 `unknown_entries` / `unknown_task_type` 与未登记类型条款；`test_tasks.cpp`（Reject/Preserve、幂等、GET 降级、整份保存保留、单项改参拒绝）、`test_task_executor.cpp`（选区拒绝与禁用不阻塞）、`test_config.cpp`（整份配置保留）已覆盖。

## P2 · 各任务表单功能缺口

### P2.1 Fight 理智作战

| 缺口 | 说明 | 上游依据 | MaaWeb 依据 |
| --- | --- | --- | --- |
| 第三方上报仍为任务级字段 | `report_to_*`/ID 未从全局 `third_party` 注入；关闭上报后旧 ID 仍可能随 params 下发（013 S3） | `FightTaskUserControlModel.cs:1401-1424`、`AsstFightTask.cs:78-97,110-121` | `task_registry.cpp:95-98,300-356`、`param-layout.ts:59-66,166-171` |
| `HideUnavailableStage` 未联动重置 `StageResetMode` | 勾选隐藏不可用关卡只关闭备选关卡，未把 `stage_reset_mode` 设为 `current` | `FightTaskUserControlModel.cs:1181-1198` | `fight-form.svelte:372-382` |
| 手动关卡缺别名/显示名映射 | 关闭手动输入时未归一化已有计划；手输未将「龙门币/经验/红票/碳」等映射为关卡代码 | `FightTaskUserControlModel.cs:239-250,352-369,1235-1264` | `fight-form.svelte:337-343`、`param-stage-field.svelte:172-180`、`webui/src/tasks/fight.cpp:64-97` |
| `StageResetMode` 默认值不同 | MaaWeb 默认 `ignore`，上游默认 `current`；未知/过期关卡也不回写归一化 | `FightTask.cs:141`、`FightTaskUserControlModel.cs:1532-1552,1625-1641` | `webui/src/tasks/fight.cpp:212`、`fight-form.svelte:346-355`、`param-stage-field.svelte:84-93` |
| 目标库存未同轮实时更新 | 所有目标使用启动时仓库快照；上游前序掉落影响后续目标并按最新库存重算缺口（011 已列后续待办） | `FightTaskUserControlModel.cs:146-210,1317-1391` | `webui/src/tasks/fight.cpp:234-246` |
| 运行中锁定矩阵不一致 | `series` 运行中仍可改；应可改的源石勾选/隐藏不可用关卡/周计划被锁；数量/目标库存切换整组禁用；上游代理倍率运行中禁用 | `FightTaskUserControl.xaml:129-148,269,514-552` | `fight-form.svelte:190,240-242,354,381,393`、`fight-drops.svelte:156-167` |

其他细节：
- `series` 默认值三处不一致：descriptor `1`、表单回退 `1`、新建任务特判 `0`；上游默认 `0`（AUTO）。（`task_registry.cpp:94`、`fight-form.svelte:43`、`tasks.svelte.ts:340` vs `FightTask.cs:85`）
- 「仅本轮生效」只覆盖源石，未覆盖药剂/次数/指定材料。（`FightTaskUserControl.xaml:45-47,53-55,66-68,120-122`）
- 碎石数量最小值 `1` vs 上游 `0`。（`fight-form.svelte:193-202`）
- 关闭备选关卡后仍保留隐藏候选列表，重新开启会恢复旧列表；上游折叠为仅首项。（`fight-params.ts:34-43`、`FightTaskUserControlModel.cs:1093-1120`）
- 文案/tooltip 未完全复用：源石确认说明/警告、手动关卡提示、隐藏不可用关卡、活动信息仅在临期药勾选时显示、过期关卡样式等。（`zh-cn.ts:214-256`、`fight-form.svelte:310-334`、`param-stage-field.svelte:41-47`）

### P2.2 Recruit 自动公招

| 缺口 | 说明 | 上游依据 | MaaWeb 依据 |
| --- | --- | --- | --- |
| 第三方上报未全局化 | 4 个字段仍在 Recruit 高级页；全局 `third_party` 默认开启但未注入，新建默认相反；关闭上报后未剥离 ID；上游队列公招实际未赋 `YituliuId` | `RecruitTaskUserControlModel.cs:343-346`、`AsstRecruitTask.cs:123-146,171-189`、`ThirdParty.cs:27-33` | `task_registry.cpp:170-173`、`config_store.cpp:47-49`、`param-layout.ts:99-102,231-235` |
| `expedite_times` 序列化不一致 | WPF 无独立次数输入，开启加急时固定发送 `times`，关闭不发送；MaaWeb 独立字段默认 `0` 且不联动 | `RecruitTaskUserControlModel.cs:332-334`、`AsstRecruitTask.cs:69-72,161,176-179` | `task_registry.cpp:169`、`param-layout.ts:89-91,222-224`、`recruit-params.ts:9-28` |
| `level3_recruitment_permit_reserve` 无范围校验 | WPF 强制 1–999；MaaWeb params 无 min/max（gui 缓存却校验），负数/0 可通过原始 JSON 写入 | `RecruitTaskUserControl.xaml:143-150`、`RecruitTaskUserControlModel.cs:201-210` | `task_registry.cpp:165`、`param-schema.ts:410-418`、`param-recruit-reserve.svelte:20-31`、`task_queue.cpp:59-70` |
| 5/6 星 `recruitment_time` 未强制 540 | 原始 JSON 写入非 540 值会原样下发，界面仅只读显示 | `AsstRecruitTask.cs:113-121,165-170` | `param-stars-field.svelte:29-47,121-125`、`task_registry.cpp:365-370`、`recruit-params.ts:25` |
| `select`/`confirm` 校验不严 | 只检查数字，允许小数、负数、99 星等 | `RecruitTask.cs:83-110`、`RecruitTaskUserControlModel.cs:349-371` | `task_registry.cpp:358-364`、`param-schema.ts:331-343` |

其他细节（P3）：
- Tag 列表只在 UI 编辑时 trim/去重，原始 JSON/旧配置不规范化（WPF `OnDeserialized` 即规范化）。（`RecruitTask.cs:122-135` vs `recruit-params.ts:46-56`、`param-field.svelte:91-96`）
- 保留词条候选顺序按字节序 vs 资源顺序。（`webui/src/resources/recruit_tag_catalog.cpp:17,41-58` vs `RecruitTaskUserControlModel.cs:57-76`）
- Tooltip/文案差异：`HighPriority.Tip` 追加说明、6 星提示位置、星级标签连字符、部分 en-us 文案。（`zh-cn.ts:281-286,421`、`en-us.ts:300-306,451`；加急许可 `*` 与「仅生效一次」提示已在 P1.3 对齐）

### P2.3 Infrast 基建换班

| 缺口 | 说明 | 上游依据 | MaaWeb 依据 |
| --- | --- | --- | --- |
| 自定义方案完成后不轮换 | 上游 `TaskChainCompleted(Infrast)` 时 `IncreaseCustomInfrastPlanIndex` 自增/循环并输出计划日志；MaaWeb 无完成回写与 `PlanIndexAutoSwitch` 日志 | `AsstProxy.cs:1597-1606`、`InfrastTaskUserControlModel.cs:641-693` | `infrast-params.ts:388-406`、`webui/src/tasks/infrast.cpp:1-96`、`run-log.svelte.ts:65-90` |
| 菲亚梅塔槽位左移 | 配置为压缩数组；把 2 号位设为「无」后 3 号位值前移，无法保留中间空槽位 | `InfrastTask.cs:86-95`、`InfrastTaskUserControlModel.cs:308-324,744-762`、`AsstInfrastTask.cs:121-124,137` | `infrast-params.ts:268-304`、`infrast-fiammetta-field.svelte:19-45` |
| `threshold` 无范围校验/归一化 | 原始 JSON/API 写入 `30` 时界面显示 30%，但保存/启动仍把 `30` 发给 core（core 读 0–1 比例）；负数/极大值不拦截 | `InfrastTask.cs:47-49`、`InfrastTaskUserControlModel.cs:744-749` | `infrast-params.ts:253-264`、`task_registry.cpp:135`、`tasks.svelte.ts:551-555,808-811` |
| `gui.infrast` 无 daemon 校验/规范化 | Fight/Recruit 有 `normalize_*_gui`，Infrast 的 `rooms/plan_auto/use_weekly_schedule/weekly_schedule` 不做类型/结构/范围校验；加载队列时只补默认不重建 rooms | `InfrastTask.cs:120-194`、`InfrastTaskUserControlModel.cs:98-142,371-397` | `task_queue.cpp:142-160`、`tasks.svelte.ts:551-555,642-643` |
| `facility` 未限制合法房间 | 任意字符串可通过原始 JSON/API 保存，启动时 core 因未知设施拒绝 | `InfrastRoomType.cs:16-72`、`InfrastTaskUserControlModel.cs:742-746`、`AsstInfrastDef.h:82-85` | `task_registry.cpp:129-130`、`param-schema.ts:398-409`、`infrast-params.ts:153-160,187-195` |

其他细节：
- 缺 `facility` 时默认全不选，上游默认 11 个房间全选。（`InfrastTask.cs:143-144` vs `infrast-params.ts:94-114,162-168`）
- 关闭周计划仍保留 `weekly_schedule` 数组；星期顺序按周一开始 vs 上游周日开始；星期展示用 `Intl short` vs 本地化全称。（`infrast-form.svelte:108-122,315-327`、`infrast-params.ts:51` vs `InfrastTask.cs:120-148`、`WeeklyScheduleItem.cs:22`）
- 非 Custom 模式仍下发旧 `filename`/`plan_index`；原始 JSON 写入的 `fiammetta_targets` 未过滤空白/去重/截断；Normal 模式 `facility` 顺序与 WPF 不同（core 不敏感）。（`AsstInfrastTask.cs:121-150` vs `infrast-params.ts:84,162-168,283-297`）
- 不展示方案根标题/描述、上传原文件名、解析失败日志；缺 `Infrast.Custom.FileParseFailed`/`PlanIndexAutoSwitch`/`PlanSelectOutOfIndex`/`Title`/`SkippedWeeklySchedule` 等文案。（P3）
- 设施拖拽排序未做（仅上下移），[011](011-taskqueue-parity.md) 已记为可选；[025](025-dnd-kit-sortable.md) 已纳入 S3。
- 方案导入无删除/覆盖入口，[023](023-resource-data-api-parity.md) 已记为取舍，不算缺口。
- 低优先 tooltip/标签差异：Custom/Rotation 仍显示「列表顺序不生效」提示、缺 `Infrast.Preset.UserDefined` 展示、缺少拖动提示等。（P3）

### P2.4 Mall 信用交易所

| 缺口 | 说明 | 上游依据 | MaaWeb 依据 |
| --- | --- | --- | --- |
| 缺「仅一次/天」开关与记录 | 访好友、信用作战各有 `*OnceADay` 开关（信用作战默认 true），仅 GUI 字段不发送 core，并以 `LastTime` 判定当日是否跳过；MaaWeb 无字段、无记录，每次 Start 都重新 `credit_fight` | `MallTaskUserControl.xaml:24-38,54-68`、`MallTask.cs:50-70,100-134`、`MallTaskUserControlModel.cs:62-66,107-111,240-242`、`AsstProxy.cs:2357-2382` | `task_registry.cpp:113-125`、`param-schema.ts:37-47`、`param-layout.ts:173-179` |
| 优先/黑名单默认值缺失 | WPF 默认 `招聘许可` 与 `碳;家具;加急许可`，新任务会携带；MaaWeb descriptor 默认空数组、新建写 `{}`，不填就发送空参数 | `MallTask.cs:75,80`、`AsstMallTask.cs:56-63`、`Res/zh-cn.xaml:1467,1477` | `task_registry.cpp:118-119,217-221,303-305`、`tasks.svelte.ts:340`、`param-field.svelte:161-173` |
| `formation_index` 仍为裸数字 | 应为 0（当前编队）+ 1–4 下拉，`credit_fight` 关闭时隐藏；MaaWeb 无 min/max，可保存任意整数，仅禁用不禁隐藏 | `MallTaskUserControl.xaml:69-85`、`MallTaskUserControlModel.cs:80-87` | `task_registry.cpp:124`、`param-schema.ts:46`、`param-layout.ts:179`、`param-field.svelte:282-291` |
| 缺客户端默认黑名单 | 按客户端类型并入 3 名干员（Official/Bilibili 讯使/嘉维尔/坚雷等）；MaaWeb 无派生 | `MallTaskUserControlModel.cs:43-51,245` | `task_registry.cpp:232-253,378-396` |
| 缺跨 Fight 空关联动 | 启用中的 Fight 存在默认空关时 WPF 跳过信用作战并记 `Mall.CreditFight.WhenOF1Warning` | `MallTaskUserControlModel.cs:210-240` | `task_registry.cpp:294-356` |

其他细节：
- 缺「接收室选项需在基建中设置」提示块及对应文案。（P3）
- `buy_first` 缺 WPF 彩蛋 tooltip `Mall.Drink`；常规区字段顺序与 WPF 不同。（P3）
- 字符串数组规范化差异：WPF setter 处理中文分号并 trim，MaaWeb 仅在表单编辑时拆分/去重/去空，原始 JSON 可写脏值。（P3）

### P2.5 Award 领取奖励

| 缺口 | 说明 | 上游依据 | MaaWeb 依据 |
| --- | --- | --- | --- |
| 凭证交易所月度兑换整套缺失 | 绿/黄/红票商店与子选项（默认值见 `AwardTask.cs:63-108`）；实际发送 core 的仅 6 个键：`green_ticket_floor1`、`green_ticket_floor2_headhunting_permit`、`green_ticket_floor2_recruitment_permit`、`yellow_ticket_headhunting_permit`、`yellow_ticket_module_data_block`、`red_ticket_module_data_block`；三个 `*_ticket_store` 开关和三个 `*LastDate` 属 GUI，不发送 core | `AwardTaskUserControl.xaml:47-114`、`AwardTask.cs:63-133`、`AsstAwardTask.cs:73-104`、`AwardTaskUserControlModel.cs:297-334` | `task_registry.cpp:102-112`、`param-schema.ts:28-36`、`param-layout.ts:58`、`zh-cn.ts`/`en-us.ts` 无相关键 |
| `recruit` 标签错误且缺 Tooltip | 实际是「每日免费单抽」（`Gacha.ReceiveFreeGacha`），MaaWeb 标成「领取公开招募奖励」 | `AwardTaskUserControl.xaml:25-30`、`Res/zh-cn.xaml:1289-1290` | `param-schema.ts:31`、`zh-cn.ts:680`、`en-us.ts:742`、`param-layout.ts:374-376` |
| 缺危险选项二次确认 | 开启免费单抽弹 `Gacha.Warning`，开启黄票商店弹 `YellowTicketStore.Warning`，取消需回退开关 | `AwardTaskUserControlModel.cs:64-87,164-189`、`Res/zh-cn.xaml:1309,2119` | `param-field.svelte:233-245` |
| 月度兑换条件序列化与跳过缺失 | 按 `Store && !IsExchangedThisMonth(LastDate)` 生成 `due`，由 `due` 门控 6 个 core 键；新追加任务已兑换时打印 `MonthlyExchange.Skipped`；修改绿/黄票子项清空对应 LastDate | `AwardTaskUserControlModel.cs:137-159,194-229,297-334`、`AwardTask.cs:120-134` | 无 LastDate/gui.award，`tasks.svelte.ts:527-557` |
| 月度子任务事件未接入 | `MonthlyGreen/Yellow/RedTicketCompleted` 回写 LastDate；`*Underfunded`、`YellowTicketBalanceUnrecognized` 日志；当前全部落入 `Filtered` | `AwardTaskUserControlModel.cs:239-279`、`Res/zh-cn.xaml:2097-2107` | `event_normalizer.cpp:222-274,479-522` |

其他细节：
- 月度字段仅在运行中不处理（core `AwardTask.cpp:57-102`），新增 descriptor 必须标 `runtime_editable=false`。
- 旧/导入配置里的月度键目前作为未知 params 透传，既不可编辑也不校验。
- 复制任务未清空执行记录（随 [011 P2.5](011-taskqueue-parity.md#p25-任务级-gui-状态与执行记录cleartaskdata)）。
- 注意：011 P2.4 文字把三个 store 开关列进「序列化」清单不准确，实际 core 只读取上述 6 个键；落地前需同步修正文档与 descriptor。

### P2.6 Roguelike 肉鸽

**联动与参数语义**

| 缺口 | 说明 | 上游依据 | MaaWeb 依据 |
| --- | --- | --- | --- |
| 主题切换不联动重置 | 切换主题时 WPF 重建难度/策略/职业组/分队选项并重置越界值；Web 仅过滤下拉候选且保留旧值 | `RoguelikeTaskUserControlModel.cs:111-174,265-305,417-438` | `param-layout.ts:472-487`、`param-field.svelte:145-158` |
| `difficulty` 默认值与校验 | WPF 默认 `int.MaxValue`（MAX），选项仅 `-1/MAX/0..上限`；Web 默认 `-1` 且后端只校验整数 | `RoguelikeTask.cs:52`、`RoguelikeTaskUserControlModel.cs:74-109,423-428` | `task_registry.cpp:181`、`param-difficulty-field.svelte:33-60`、`param-layout.ts:489-496` |
| 分队/职业组无下拉 | `squad`/`collectible_mode_squad` 与 `roles` 应为按主题/模式变化的下拉；Web 均为自由文本且无默认值 | `RoguelikeTaskUserControlModel.cs:152-305`、`RoguelikeTaskUserControl.xaml:66-106` | `task_registry.cpp:182-183,201`、`param-field.svelte:310-318` |
| 旧模式未迁移 | WPF 已移除 `10001` 快速通过、将 `30001` 迁移为 `30003`；Web 仍视为合法枚举且不迁移 | `RoguelikeTask.cs:244-268,314-360`、`RoguelikeTaskUserControlModel.cs:111-150` | `task_registry.cpp:180`、`param-schema.ts:199-206`、`zh-cn.ts:695-696` |
| 投资模式联动缺失 | `mode=Investment` 应自动开启投资并禁用开关；投资字段仅在开启时发送；`stop_when_investment_full` 仅投资模式发送；`investment_with_more_score` 仅投资且非黑流；`stops` 仅 Exp；`refresh_trader_with_dice` 仅水月 | `RoguelikeTaskUserControlModel.cs:449-461,1740-1747`、`RoguelikeTaskUserControl.xaml:259-265`、`AsstRoguelikeTask.cs:321-326,358-362,404-405` | `param-layout.ts:238-347`、`task_registry.cpp:188-195,294-385` |
| 直升/只凹直升条件不全 | 应限定 `Collectible` + 水月/萨米 + 四种战术分队，且与助战互斥；Web 只看 `mode` 与 `start_with_elite_two` | `RoguelikeTaskUserControl.xaml:333-355`、`RoguelikeTaskUserControlModel.cs:583-599,742-753,1718-1753` | `param-layout.ts:296-305` |
| `find_playTime_target` 非可选节点 | 应为 `Ling/Shu/Nian` 下拉默认 1；Web 为整数输入默认 0（非法） | `RoguelikeTask.cs:144,420-441`、`RoguelikeTaskUserControlModel.cs:918-930` | `task_registry.cpp:207`、`param-schema.ts:185-229` |
| 默认值多处偏差 | `starts_count` 2147483647 vs 999999；`investments_count` 2147483647 vs 999；三个迭代开关 false vs true；`blackflow_strategy` "" vs `ending1`；`blackflow_start_reward_priority` [] vs 十二项默认序；`collectible_mode_start_list` {} vs 默认热水壶/希望/构想 | `RoguelikeTask.cs:50-242`、`RoguelikeTaskUserControlModel.cs:61-72,642-674` | `task_registry.cpp:175-216,294-311`、`tasks.svelte.ts:328-342` |

**开局干员 / 收藏品 / 密文板 / 黑流**

- `collectible_mode_start_list` 是裸 JSON，应为按主题的多选（默认项与主题差异）；`collectible_mode_roles`/`collectible_mode_core_char_list` 上游由界面派生，Web 当作可编辑字段。（`RoguelikeTaskUserControlModel.cs:642-687,1112-1147,1788-1807`、`AsstRoguelikeTask.cs:287-296,363-371` vs `task_registry.cpp:197,202-203`、`param-layout.ts:339-346`）
- `first_floor_foldartal` / `start_foldartal_list` 缺独立开关与条件（生活至上分队、最多 3 项、空值不发送）；`expected_collapsal_paradigms` 存储形态/规范化差异。（`RoguelikeTask.cs:201-223`、`RoguelikeTaskUserControlModel.cs:692-736,1724,1775-1780` vs `task_registry.cpp:198,208`、`param-layout.ts:264-271`）
- BlackFlow：缺 `BlackFlowFastFlight` / `BlackFlowStartRunFastFlight` 两个 GUI 开关及派生（特勤分队/稳扎稳打/机械师锁定、不发送 strategy 等）；`blackflow_strategy` 应为结局下拉；`blackflow_start_animals` 应为两只动物下拉且羽蛇唯一并掩码奖励；`blackflow_start_rewards` 应为分两组勾选而非裸位掩码；`blackflow_start_reward_priority` 应为 12 项固定排序；实托邦需难度门控。（`RoguelikeTask.cs:151-189,263-267,375-404`、`RoguelikeTaskUserControlModel.cs:933-1147,1766-1772`、`AsstRoguelikeTask.cs:256-348` vs `task_registry.cpp:211-215`、`param-layout.ts:318-338`）
- `start_with_seed` 缺独立开关与格式校验正则；`use_nonfriend_support` 缺显隐/启用条件；`MonthlySquad` 模式下 `use_support`/`use_nonfriend_support` 仍显示；月度/深入开关未按模式门控发送。（`RoguelikeTask.cs:79-84,129-139,240-242`、`RoguelikeTaskUserControlModel.cs:1164-1190,1755-1783`、`RoguelikeTaskUserControl.xaml.cs:46-55,69-113` vs `param-layout.ts:104-133,245-256,306-317`、`task_registry.cpp:204-206,210`）
- 缺干员候选/客户端过滤/本地化名与校验反馈；缺 `gui.roguelike`；缺大量组合校验（种子正则、数组结构、模式/主题范围、12 项不重复等）。（`RoguelikeTaskUserControlModel.cs:307-359,521-578`、`AsstRoguelikeTask.cs:245-411` vs `task_registry.cpp:294-385`、`param-schema.ts:326-438`）
- 缺等待战斗结束（Wait & Stop）与 `RoguelikeDelayAbortUntilCombatComplete`（归 [018](018-global-settings-parity.md) / [011 P3.5](011-taskqueue-parity.md)）。（P2/P3）
- 低优先文案：字段标签措辞、主题推荐配置提示、逐动物/奖励 tooltip、种子格式错误、`core_char_list` 帮助仍写裸 JSON 等。（P3）

### P2.7 StartUp / CloseDown / SwitchTheme / 其他任务

**StartUp**
- 剩余：缺「立即切换」手动执行入口（`Connection.AccountSwitch.ManualRun`，若后端提供触发能力）；运行中可编辑性与上游不同：上游整块 `IsEnabled=Run.Idle`，MaaWeb 标为可热更新。（`StartUpTaskUserControl.xaml:23-62`、`StartUpTaskUserControlModel.cs:55-81`、`TaskQueueView.xaml:655-657` vs `task_registry.cpp:78-81`）[013 S2；开关/显隐/门控/trim/迁移已随 P1.4 完成]

**CloseDown**
- 无字段描述符却走原始 JSON 编辑器且可透传任意参数；上游该类型无表单、仅由 PostAction/定时触发。建议补只读/提示或归入后处理内部类型。（`AsstCloseDownTask.cs:26-41`、`TaskQueueViewModel.cs:1793-1807` vs `task_registry.cpp:83-85`、`param-form.svelte:43,336-345`）

**SwitchTheme**
- 未发现字段/校验/序列化缺口；仅删除按钮常驻、空列表由 core 回调跳过、额外原始 JSON 入口等已记录取舍。

**Custom**
- 缺 debug 入口（WPF `ShowDebugTask`：debug 版本或 `DEBUG` 文件）与专用逗号输入/预览表单；`task_names`/`sequential`/`params` 无 descriptor 与校验，只能裸 JSON。（`CustomTaskUserControl.xaml:18-33`、`CustomTaskUserControlModel.cs:36-91`、`CustomTask.cs:25`、`AsstCustomTask.cs:22-35`、`TaskQueueViewModel.cs:783-788,1806,2478` vs `task_registry.cpp:73-76`、`tasks.svelte.ts:64,70-80`）

**OperProgress**
- 已注册且添加菜单可见，但仅裸 JSON，新条目 `{}` 启动会因缺 `plans` 失败。缺在线编辑器链接、折叠/清空/剪贴板解析、干员搜索与添加（依赖干员目录）、逐项计划卡片（Elite 0–2、SkillLevel 0/2–7、Mastery 0–3、ShowRole、删除、拖拽）、`plans` 字段结构与校验、空计划跳过、`OperProgressSummary/Detail` 完成回写与文案。（`OperProgressTaskUserControl.xaml:36-478`、`OperProgressTaskUserControlModel.cs:91-430`、`OperProgressTask.cs:34-77`、`AsstOperProgressTask.cs:28-56`、`MaaCore/Task/Interface/OperProgressTask.cpp:20-160` vs `task_registry.cpp:71-76`、`tasks.svelte.ts:77,328-347`、`param-schema.ts:5-128`）
- 建议先补最小 `plans` 校验/提示避免误导，再按 [011 P3.4](011-taskqueue-parity.md) 做完整编辑器。

**UserDataUpdate / DepotMaintain**
- 均未注册：添加菜单无项、无表单、执行链缺失。兼容降级已随 P1.7 落地——`GET /api/tasks` 不再 500，`PUT /api/tasks` / `PUT /api/config` 原样保留并上报 `unknown_entries`，队列页只读展示并可移除，`POST /api/start` 选区内含此类条目拒绝启动。
- UserDataUpdate：配置 `UpdateOperBox`/`UpdateDepot`/`TriggerInterval`（每次/每天/每周）；表单展示上次同步时间；执行器需支持一条目展开 `OperBox`/`Depot` 0~2 条 core 任务，以及一图流 OpenAPI 无 core 任务分支；按游戏日/ISO 周判断是否到期并跳过。（`UserDataUpdateTask.cs:28-34`、`UserDataUpdateTriggerInterval.cs:16-21`、`UserDataUpdateTaskUserControl.xaml:20-54`、`UserDataUpdateTaskUserControlModel.cs:48-220`）
- DepotMaintain：配置 16 个字段 + `PlanList`；常规区计划摘要、工具栏、预设（芯片/CE/AP/CA/活动）、计划卡片（关卡/材料/数量/药剂/源石、手动关卡）；高级区行为开关、关卡与战斗、理智恢复与活动信息；执行器需展开 Depot 识别 + 多条 Fight，接库存/关卡/活动/第三方快照并支持跳过/排序/预检/实时重算。（`DepotMaintainTask.cs:28-93`、`DepotMaintainTaskUserControl.xaml:30-468`、`DepotMaintainTaskUserControlModel.cs:150-680,868-1040`）
- 二者均属 [011 P3.4](011-taskqueue-parity.md) 大块能力；P1.7 兼容修复已完成，剩余为完整实现。

## P2.8 跨任务共性问题

1. **全局设置未注入任务**：`third_party` 配置已有但未注入 Fight/Recruit；Mall 客户端默认黑名单同样缺失（[013](013-task-settings-linkage.md) S1 完成 `client_type/server` 派生，S2 完成 StartUp 门控）。
2. **任务级 `gui` 与 `ClearTaskData`**：仅 fight/recruit/infrast/startup；复制任务深拷贝 `gui`，无清空执行记录机制；缺 mall/award/roguelike 状态（[011 P2.5](011-taskqueue-parity.md#p25-任务级-gui-状态与执行记录cleartaskdata)）。
3. **条件序列化/规范化层缺失**：WPF 构造 `Asst*Task` 时按模式/主题/开关裁剪隐藏字段并做派生；MaaWeb 多数原样下发 `params`，隐藏字段旧值会残留。
4. **默认值未写回 params**：新任务只创建 `{}`，descriptor 默认值仅用于展示，导致缺省行为与 WPF 不一致（Mall 黑名单、Roguelike 多项、Fight `series` 等）。
5. **校验不完整**：前端依赖 descriptor min/max/enum，后端仅通用类型 + Recruit 特例；原始 JSON/外部 API 可写入大量非法/越界值。
6. **运行中锁定/热更新契约需逐任务对账**：Fight/StartUp/CloseDown/Roguelike 存在与上游不一致的锁定矩阵或可编辑性声明。

## PostAction（后处理）与配置契约提醒

- 整套缺失：无配置读取/表单/队列摘要入口/执行链；队列页只有三栏，无后处理设置面板。
- **上游实际持久化**：`Configuration/Single/Settings/Gui.cs:61` 的 `Gui.PostActions` 位标志（`PostActionSetting.cs:30-92`），`Once` 仅内存态不持久化（`PostActionSetting.cs:97-116,515-545`）。[011 P3.1](011-taskqueue-parity.md) 所写「独立 `post_action` 对象」与当前上游不符，落地前需先修正契约。
- 面板包含 Once、Clear（左键清空/右键清空并设 Once）、退出方舟、返回桌面、退出模拟器、退出 PC 客户端、退出自身、无其他 MAA 判断、锁屏/睡眠/休眠/关机（互斥）、出错跳过、全选项右键「Once 并勾选」；可见性/互斥依赖 PC 连接模式（`PostActionUserControl.xaml:24-125`、`PostActionSetting.cs:97-606`）。
- 摘要入口：`ActionTitle`（Once 时追加 `(Once)`）与 `ActionDescription`；齿轮切换面板（`TaskQueueView.xaml:496-536,622-709`）。
- 执行链：自然完成与时长上限停止后执行，`SkipOnError` 语义，顺序 BackToAndroidHome → CloseDown/ExitPCClient → ExitEmulator → ExitSelf → 电源动作，带平台能力分级与日志提示（`TaskQueueViewModel.cs:505-740`、`AsstProxy.cs:3995-4014`）。
- 关联：`RunDurationLimitExecutePostActions` 等运行时设置归 [018](018-global-settings-parity.md)，CloseDown 与后处理语义需统一。

## 添加菜单与页面辅助

- 添加菜单目前 9 项（`StartUp/Fight/Infrast/Recruit/Mall/Award/OperProgress/Roguelike/SwitchTheme`）；WPF 非 debug 11 项 + debug 1 项。缺 UserDataUpdate、DepotMaintain（随未注册任务）、debug-only Custom 入口与 debug 判定、新任务红点与 `AddTaskMenuSeenVersion` 元数据。
- 无字段表类型显示「JSON 高级」徽标，导致 OperProgress 被当作高级类型；补齐字段后自然消失。
- 新配置默认队列：WPF 初始化内置 8 项任务，MaaWeb 默认空队列；按 [011](011-taskqueue-parity.md) 取舍不照搬。
- 页面辅助项（非表单字段，但与本页联动）仍缺：等待并停止（Wait & Stop）、自动重载资源、单次运行时长限制、今日开放关卡/活动全局提示、作战日报入口（分属 [011 P3.5](011-taskqueue-parity.md)、[018](018-global-settings-parity.md)、[019](019-daily-report.md)）。

## 建议实施顺序

1. **P1 行为修正**：Infrast 周排班与方案时间轮换可靠性（027）；Recruit 加急许可语义（已完成）；StartUp 客户端/PC 门控与 `account_name` 清理（已完成）；未知任务类型加载降级（已完成）。
2. **P2 数据正确性**：Mall 默认优先/黑名单与编队下拉、仅一次/天；Award 标签修正 + 月度兑换全套（含记录）；Infrast 菲亚梅塔槽位与阈值校验；Roguelike 默认值/条件序列化与开局干员表单；Fight/Recruit 第三方上报全局化（[013 S3](013-task-settings-linkage.md)）。
3. **P2/P3 大块能力**：Roguelike 完整表单、OperProgress/UserDataUpdate/DepotMaintain、PostAction、ClearTaskData/执行记录回写、Roguelike Wait & Stop。
4. **改由 [027](027-schedule-kernel.md) 统一覆盖**：Infrast 周排班与方案时段（P1.1 / P1.2）、Mall 每日与 Award 月度记录（P1.6）不再按单表单逐个实现，统一走日程内核的 M5.0–M5.2（见 [002](002-mvp.md)）；其余条目顺序不变。

## 已确认对齐的关键项（摘要）

- **Fight**：关卡目录/活动状态接入、备选关卡与周计划跳过、临期药与 48h 公式、指定掉落与目标库存跳过、剿灭/自定义关卡、源石一次性确认、常规/高级分区与原始 JSON 逃生口。
- **Recruit**：星级/时间/策略/两类 Tag 多选与词典、GUI 偏好缓存、`server` 派生、基础序列化键与默认值、运行中可热更标记。
- **Infrast**：三模式显隐与联动、方案目录/导入/逻辑 ID、房间表投影与顺序、菲亚梅塔三槽位（除压缩数组问题外）、跨设施组合、周计划表单、默认值补齐与 tooltip、运行中锁定。
- **Mall/Award**：现有基础字段键名/默认值、常规/高级分组、Mall 购物/信用作战禁用联动、现有 tooltip、Award 基础 7 字段与 core 对齐。
- **Roguelike**：descriptor 已覆盖当前 WPF 发送的全部直接 core 键、主题/难度上限表、模式候选主体、主要显隐规则、常规/高级分区、后端通用类型/枚举/范围校验基础。
- **StartUp/CloseDown/SwitchTheme**：`client_type` 派生注入与剥离、StartUp 唯一性、SwitchTheme 主题列表与运行中锁定、CloseDown 客户端派生。
