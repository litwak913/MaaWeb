# 011 · 一键长草页与 MaaWpfGui 缺口盘点与优先级

> 基准：`MaaWpfGui/Views/UI/TaskQueueView.xaml`、`Views/UserControl/TaskQueue/*`、`ViewModels/UI/TaskQueueViewModel.cs`、`ViewModels/UserControl/TaskQueue/*`；参考实现版本为当前 `~/Repo/MaaAssistantArknights`。
> 现状：`front/src/routes/index.svelte`、`front/src/lib/components/tasks/*`、`front/src/lib/api/tasks.svelte.ts`、`front/src/lib/tasks/param-schema.ts`、`webui/src/tasks/task_registry.cpp`。
> 关联文档：[M3 收尾](archive/010-m3-frontend-wrapup.md)、[日志展示](012-subtask-log-parity.md)、[任务配置与设置页联动](013-task-settings-linkage.md)、[资源接口（一）](archive/014-resource-data-api.md)、[资源接口（二）](023-resource-data-api-parity.md)、[Copilot](016-copilot-parity.md)、[工具箱](017-toolbox-parity.md)、[全局设置](018-global-settings-parity.md)、[作战日报](019-daily-report.md)、[更新](020-update-parity.md)、[后续需求](003-backlog.md)、[连接设置](004-connection-settings.md)、[任务表单缺口审计（2027-01-02）](026-task-form-gap-audit.md)、[统一日程内核（2027-01-02）](027-schedule-kernel.md)。
> 本文是**缺口盘点与优先级排序**，沿用 [M3 前端决策](archive/005-m3-frontend.md)和[项目决策](000-overview.md)。动工前把对应条目移入[当前里程碑](002-mvp.md)并补验收标准；涉及新 API / 配置 schema / 任务类型注册的条目先同步[架构说明](001-architecture.md)。
> [已完成项与验收记录](archive/011-taskqueue-parity-completed.md)包括 P0 日志与运行状态、P1 队列操作、P2 已实现的表单和资源接口、P3.4 SwitchTheme。下文保留原编号。

## 原则

- 差异化优先（D1）：核心闭环（连接 → 编排 → Start/Stop → 实时日志）优先于全功能对齐。
- 能前端单独做的先做；需要后端 schema/API/资源接口的单独标明改动面，不混成前端任务。
- 原版 WPF 中属于工具箱或其它页面的能力（Copilot、生息演算、卫戍协议、仓库/干员识别、教程关等）不进入本页缺口，分别按 [016](016-copilot-parity.md)/[017](017-toolbox-parity.md) 等独立计划处理。
- 显式保存、`squad` 文本输入、移动端堆叠、添加菜单范围等见文末「有意取舍」。

## 优先级总表

| 优先级 | 主题 | 主要改动面 | 说明 |
| --- | --- | --- | --- |
| **P1** | 启用三态（可选） | 前端 + 配置 schema / 后端校验 | 其余队列操作已实现，触屏拖拽另见 [025](025-dnd-kit-sortable.md) |
| **P2** | 参数表单完整度：Recruit / Infrast / Fight 下拉与联动、通用表单机制、资源接口、descriptor 补全 | 前端 + `task_registry` / 资源数据接口 / 配置 schema | 把裸数字/自由文本/JSON 文本框替换为 WPF 同款选项与联动 |
| **P3** | 大块跨端能力：PostAction、定时任务、Roguelike 完整表单、OperProgress / UserDataUpdate / DepotMaintain、页面辅助（Wait&Stop、时长限制、今日关卡等） | 后端配置/执行器 + 前端 + 资源接口 | 依赖 schema 扩展与新接口，按需拆分立项；日报见 [019](019-daily-report.md)、引导/运行时归 [018](018-global-settings-parity.md)、更新归 [020](020-update-parity.md)、Copilot/工具箱见 [016](016-copilot-parity.md)/[017](017-toolbox-parity.md) |

## P1 · 队列核心交互

### P1.3 条目操作

- [ ] **启用三态（可选，低优先）**：是否移植 WPF `IsEnable=null`（按全局设置/不落盘）与 `MainTasksInvertNullFunction`；涉及 config schema 与后端校验，若决定不做则在 [003](003-backlog.md) 明确记录为非目标。

---

## P2 · 参数表单完整度（优先 Recruit / Infrast / Fight）

### P2.0 通用表单机制与 descriptor 补全

字段分组、联动、帮助、原始 JSON 编辑、已核对的字段和目录接口见 [P2.0 实施记录](archive/011-taskqueue-parity-completed.md#p20-通用表单机制与-descriptor-补全)。

- [ ] **最新 WPF 序列化对账（pull 后必做）**：按当前 `MaaWpfGui/Models/AsstTasks/*` 与 `Configuration/Single/MaaTask/*` 重新核对 descriptor 与字段类型/默认值/运行中可编辑性：
  - `Award`：新增月度兑换字段（见 P2.4）；
  - `Roguelike`：核对最新 `RoguelikeTask`/`AsstRoguelikeTask` 字段（`StartingOpers` 数组、`FindPlaytimeTarget`、BlackFlow 结局/快进/开局动物、Sami 密文板、`stop_at_final_boss`/`stop_when_deposit_full`/`stop_when_level_max`、`start_with_seed`/`seed` 等），不沿用旧清单；
  - `DepotMaintain`/`UserDataUpdate` 字段按 P3.4 当前 WPF 配置对账。
- [ ] **资源/数据接口**：补齐剩余任务的候选数据。
  - [ ] 动态小游戏目录、肉鸽主题与开局候选聚合见[资源接口（二）](023-resource-data-api-parity.md)。编队编号和 SwitchTheme 主题名经审计不需要后端列表接口。

**验收**：主要任务面板不再出现需要用户手记 core 常量的自由文本/裸 JSON；字段有分组、说明与必要联动；descriptor 与 WPF 发送参数清单对齐（差异有文档说明）。

### P2.1 Recruit 自动公招

[公招表单与序列化核对](archive/011-taskqueue-parity-completed.md#p21-recruit-自动公招)已归档。其余字段差异见 [026 P2.2](026-task-form-gap-audit.md)，上报设置归 [013 S3](013-task-settings-linkage.md)。

- [ ] Native 真机运行中改参与下次启动实际效果归 [002](002-mvp.md) 跟踪。外服 `first_tags` 匹配依赖 global 资源加载。

### P2.2 Infrast 基建换班

[基建表单与验收记录](archive/011-taskqueue-parity-completed.md#p22-infrast-基建换班)已归档。当前周排班只保存配置，方案时段仍由前端解析。

> 待办：daemon 侧每周排班跳过与 `Infrast.SkippedWeeklySchedule` 日志（需任务级 GUI 字段 + 启动预检 + 运行中锁定）；方案完成后自动轮换与远程控制回写（[P2.5](#p25-任务级-gui-状态与执行记录cleartaskdata)）；设施拖拽排序（可选）。其中每周排班跳过与方案时段 daemon 解析由 [027](027-schedule-kernel.md) P1 覆盖（已推翻 [023](023-resource-data-api-parity.md) 的前端解析决定，见 [000](000-overview.md) D27）。

### P2.3 Fight 理智作战

[关卡、排班、药剂与掉落表单](archive/011-taskqueue-parity-completed.md#p23-fight-理智作战)已完成，真机记录见 [002](archive/002-mvp-completed.md)。

**后续待办** 另行评估将同轮已获得的掉落物增量计入后续任务库存。当前同一轮所有目标均使用启动时的仓库快照。

### P2.4 Mall / Award / StartUp

- [ ] **Mall**：`formation_index` 改为 WPF 固定范围的编队下拉（当前编队 0、编队 1–4，不新增后端列表接口）；访好友与信用作战的「仅一次/天」开关及任务级存储（WPF GUI 编排字段 `CreditFightLastTime`/`VisitFriendsLastTime`，不发送 core）；`credit_fight` → 编队控件的联动启用；优先列表/黑名单（`first_list`/`blacklist` 编辑与默认值）、`OnlyBuyDiscount`/`ReserveMaxCredit`/`ShoppingIgnoreBlackListWhenFull` 等已有字段的联动与 tooltip；接收室提示块；tooltip 补全。
- [ ] **Award**：对齐上游 `AwardTask`/`AsstAwardTask`：
  - 基础：`award`/`mail`/`recruit`（标签修正为「每日免费单抽」）/`orundum`/`mining`/`specialaccess`/`signinevent`；
  - **凭证交易所月度兑换**：绿票商店（`green_ticket_store` + 第一层全部购买 `green_ticket_floor1` + 第二层寻访凭证 `green_ticket_floor2_headhunting_permit` + 招聘许可 `green_ticket_floor2_recruitment_permit`）、黄票商店（`yellow_ticket_store` + 寻访凭证 `yellow_ticket_headhunting_permit` + 模组数据块 `yellow_ticket_module_data_block`）、红票商店（`red_ticket_store` + 模组数据块 `red_ticket_module_data_block`）；**core 只读取 6 个键**（`green_ticket_floor1`、`green_ticket_floor2_headhunting_permit`、`green_ticket_floor2_recruitment_permit`、`yellow_ticket_headhunting_permit`、`yellow_ticket_module_data_block`、`red_ticket_module_data_block`），三个 `*_ticket_store` 总开关与 `*LastDate` 属 GUI 状态、**不发送 core**（[026](026-task-form-gap-audit.md) P2.5 已记录该修正）；月度字段运行中不可改，descriptor 须标 `runtime_editable=false`；月度记录与参数门控由 [027](027-schedule-kernel.md) P2 覆盖；
  - **任务级月度完成记录**：`Green/Yellow/RedTicketStoreLastDate` 存于任务 GUI 状态（见 P2.5），当月完成后续跳过；修改绿票子选项/复制任务清空记录；远程控制按任务 ID 回写（见 [018](018-global-settings-parity.md) G5）；
  - descriptor/表单更新与 [001](001-architecture.md) 同步，并补 i18n。
- [ ] **StartUp**：账号切换/账号名/是否启动客户端保留为任务参数；[013](archive/013-task-settings-linkage-completed.md) S1 已落地全局客户端类型与 `client_type`/`server` 派生注入，S2 已落地账号切换开关（`gui.startup.account_switch_enabled`）、按客户端/PC 门控、`account_name` 规范化与迁移（2027-01-02，[026 P1.4](archive/026-task-form-gap-audit-closed.md) 关闭）。剩余手动「立即切换」入口（若后端提供触发能力）与运行中锁定差异见 [026 P2.7](026-task-form-gap-audit.md)（不重复做连接页能力，缺口归 [004](004-connection-settings.md)）。

### P2.5 任务级 GUI 状态与执行记录（ClearTaskData）

MaaWeb 将 core 参数放在 `task_queue[].params`，界面偏好放在条目级 `gui`。执行记录需要独立于可复制的偏好，保留复制时清空和远程控制回写规则。

> 2027-01-02：本节由 [027](027-schedule-kernel.md) 统一覆盖（记录形态与游戏历键、daemon 独占写、复制/导入清空、事件写回、与 `PUT /api/tasks` 的并发策略），落地后把下列条目改为已勾选。远程控制按 task ID 回写仍归 [018](018-global-settings-parity.md) G5。

- [ ] **ClearTaskData 语义**：对齐 WPF `BaseTask.ClearTaskData`——复制任务、复制配置档案（[018](018-global-settings-parity.md) G1）、重置任务时清空对应执行记录；列出各任务需要记录的数据（Award 月度日期、Mall 每日上次时间、未来周计划/引导沙盒等），提供统一接口/测试。
- [ ] **回写路径**：任务完成/特定子任务事件后由 daemon 更新记录（Award 商店完成、Mall 信用战斗/访友完成），并触发配置落盘（防抖/原子写）；远程控制（[018](018-global-settings-parity.md) G5）按 task ID 绑定并回写；运行中更新 `PUT /api/tasks` 不得覆盖并发回写（锁/版本策略）。
- [ ] **迁移兼容**：旧配置无 `gui` 状态可空缺；WPF 导入器（[018](018-global-settings-parity.md)）若读到旧记录字段可映射或丢弃并说明；测试覆盖复制清空/保存回读/运行中并发回写。

**验收**：Award 月度兑换/ Mall 仅一次天在跨日/当月重复启动时按记录跳过，复制任务或复制配置后记录清空；GUI 状态不被发送到 core 参数；配置读写/热更/回读不丢 GUI 记录且不破坏未知字段。

---

## P3 · 大块跨端能力与剩余任务类型

### P3.1 后处理（PostAction，整套缺失）

- [ ] 配置 schema 增 `post_action` 配置（同步 [001](001-architecture.md)）：`once`、`skip_on_error`、`if_no_other_maa`、`exit_arknights`、`exit_emulator`、`back_to_android_home`、`exit_pc_client`、`exit_self`、`lock_screen`、`sleep`、`hibernate`、`shutdown`。
- [ ] 后端实现任务结束/手动停止后的执行链（平台能力分级：Linux/macOS 先日志/不支持提示）；明确与定时器、时长限制、错误退出的关系。
- [ ] 前端本页补后处理设置面板（齿轮入口 + 摘要标题/描述）与「仅一次」等交互；`CloseDown` 任务类型与后处理退出游戏语义对齐（避免两套机制冲突）。
- [ ] 更新 [003](003-backlog.md)/[001](001-architecture.md)；注意外部通知与脚本钩子归 `018-global-settings-parity.md`（`ExecuteScriptOnManualStop`、通知触发条件需与后处理/手动停止联动），本项只负责后处理字段本身与执行链。

### P3.2 定时任务（TimerSettings）

> 2027-01-02：本节**后置于** [027](027-schedule-kernel.md)。027 只做薄内核（游戏历与墙钟、决策协议、执行记录、预览），不含触发器；本节落地时复用 027 的时间基准与决策协议。移植注意：上游强制定时启动只重置「右键半选」标志、**不清任何已完成记录**（`TaskQueueViewModel.cs:1254` + `2317-2341`），且分钟 `==` + 单调守卫**无错过补偿**（`TaskQueueViewModel.cs:913-918,1117,1125`），MaaWeb 需自行定义错过策略与时钟回拨处理。

- [ ] 配置 schema 增 `timers`（同步 [001](001-architecture.md)）：对齐 WPF `TimerSettings`/`Timer`——`list[{id, is_enabled(支持 null=仅一次/三态语义), config, hour, minute}]`、`force_scheduled_start`、`show_window_before_force_scheduled_start`、`custom_config`、`notify_before_scheduled_start`、`scheduled_start_notification_minutes`、`scheduled_wake_up`（系统计划任务唤醒，平台能力分级：Windows 优先，Linux/macOS 降级）；后端调度器 + 与运行态/多客户端互斥语义 + 定时配置切换（`custom_config` 对齐 [018](018-global-settings-parity.md) 配置档案）。
- [ ] **通知联动**：定时前提醒与 [018](018-global-settings-parity.md) 外部通知策略 `send_before_scheduled_start` 对接；`ReminderIntervalMinutes` 与停滞/提醒通知的语义在 [018](018-global-settings-parity.md) 统一。
- [ ] 前端设置页（或本页入口）管理定时项（增删、日期/时间、启用/仅一次、配置选择、强制启动、通知开关）；与多客户端/单 daemon 并发语义对齐（[001](001-architecture.md)）。
- [ ] 测试：到达时间触发队列、仅一次定时执行后失效、强制启动与运行中互斥、跨日/时区/错过触发策略；验收标准随立项补入 [002](002-mvp.md)。
- [ ] 原 [003](003-backlog.md)「定时任务」P1 条目已并入本项，落地时按里程碑流程移入 [002](002-mvp.md) 并补验收标准，不重复登记。

### P3.3 Roguelike 完整表单

- [ ] 主题 / 难度 / 策略 / 分队下拉与主题联动；`squad`/`collectible_mode_squad`/`roles`/`core_char` 与主题/模式联动。
- [ ] 开局干员 1/2/3 号位（`StartingOpers`/`core_char_list` 搜索/候选、每项支援开关、`UseAdditionalStartingOpers` 互斥联动）；开局收藏品奖励 `collectible_mode_start_list`/`collectible_mode_shopping` 按主题显示；Sami 密文板（`first_floor_foldartal`/`start_foldartal_list`/新分队板）、`expected_collapsal_paradigms` 坍缩范式列表。
- [ ] BlackFlow 专属整套参数（对齐当前 `RoguelikeTask`/`AsstRoguelikeTask`：开局奖励/Two 动物 `blackflow_start_animals`/utopia/培养目标/结局 `blackflow_strategy`/快速飞行/诊断等；`mode` 30001/30003 与主题联动，注意旧配置迁移规则）。
- [ ] 投资/停止条件（`stop_when_investment_full`/`stop_when_deposit_full`/`stop_at_final_boss`/`stop_at_max_level`/`stop_when_level_max`）/月度小队与深入调查自动迭代/`find_playTime_target`/刷新商店/`start_with_seed` 与种子等高级项；依赖 P2.0 的 descriptor 补全与资源接口。
- [ ] 战斗中等待再停的状态/按钮联动（见 P3.5 与 [018](018-global-settings-parity.md) `RoguelikeDelayAbortUntilCombatComplete`）。

### P3.4 其余任务类型

- [ ] **OperProgress 干员培养**：从原始 JSON 升级为计划编辑器——在线编辑器链接、清空/折叠/从剪贴板解析、干员搜索与添加、目标列表（精英化/技能）、排序与删除；依赖干员资源接口与结构化 params。
- [ ] **UserDataUpdate 更新数据**：后端注册任务类型；干员识别/仓库识别开关、上次同步时间显示、触发间隔下拉；依赖 [018](018-global-settings-parity.md) 一图流 OpenAPI/第三方设置。
- [ ] **DepotMaintain 仓库补给**：后端注册任务类型（同步 [001](001-architecture.md) 任务注册表，当前 MaaWeb 尚未注册）；按当前 WPF 字段补全——补给计划列表（`PlanList`、预算/缺口、使用药剂/石头）、预设（当前活动/永久）、`UpdateDepot`、`IsStageManually`、活动/资源全开放跳过（`SkipDuringActivity`/`SkipDuringResourceCollection`）、`OnlyFirstInsufficientPlan`、`SortByProgress`、`CountDualChipAsChipPack`、`UseAutoSeries`、`UseMedicine`/`UseStone`、`UseExpiringMedicine`、`UseExpireMedicineForActivity`（48h/当周语义）等；阶段/掉落/库存依赖 [014](archive/014-resource-data-api.md) 资源接口；与 [019](019-daily-report.md) 日报采集联动。
- [ ] **Custom 自定任务**：仅 debug 模式展示（按需，非默认缺口）；注意最新 core `CustomTask` 支持 `task_names` + `sequential` 顺序执行（[017](017-toolbox-parity.md) 牛杂/小游戏复用该语义），注册表透传/校验规则需同步 [001](001-architecture.md) 并考虑与普通队列的差异。

### P3.5 页面辅助与运行控制

- [ ] **等待并停止（Wait & Stop）**：肉鸽战斗中延迟停止（前后端状态/按钮切换 + 退出条件；`RoguelikeDelayAbortUntilCombatComplete` 配置归 [018](018-global-settings-parity.md)）。
- [ ] **自动重载资源**复选框（后端资源重载能力到位后；与 [013](013-task-settings-linkage.md) S4/[020](020-update-parity.md) 资源切换联动）。
- [ ] **限制单次运行时长**：`RunDurationLimitMinutes` + 到点停止 + 是否执行后处理（配置项归 [018](018-global-settings-parity.md) G2，执行与 P3.1 后处理联动）。
- [ ] **今日开放关卡提示 / 活动信息 / 仓库同步时间**（依赖 [014](archive/014-resource-data-api.md) 资源与 UserDataUpdate）。
- [ ] **添加菜单新任务红点**（`AddTaskMenuSeenVersion`，低优先）；**Overlay 悬浮窗开关**（[003](003-backlog.md) P2）。
- [ ] **非页面但关联**：WPF 配置只读导入器/脚本钩子/外部通知/首次引导归 [018](018-global-settings-parity.md)；作战日报归 `019-daily-report.md`；资源更新器与自更新归 `020-update-parity.md`；Copilot 归 `016-copilot-parity.md`；工具箱/小游戏归 `017-toolbox-parity.md`；多客户端类型资源切换归 [013](013-task-settings-linkage.md) S4 与 [003](003-backlog.md)。

---

## 有意取舍 / 不算缺口（避免重复立项）

- **显式保存 + dirty 标记**：保留，不改为 WPF 自动保存。
- **Roguelike `squad` 文本输入**：P3.3 之前的已知简化，后续再改下拉。
- **添加菜单仅 9 项**：工具箱/其它页面任务不进入添加菜单；P3.4 的 UserDataUpdate/DepotMaintain 属例外，需要后端注册后评估是否入菜单。
- **截图预览/截图测试按钮**：归 `004-connection-settings.md` C2，不在此重复。
- **窄屏上下堆叠**：已实现，属预期形态。
- **Copilot / 生息演算 / 卫戍协议 / 仓库/干员识别 / 自动战斗**：不在本页范围（见 [016](016-copilot-parity.md) / [017](017-toolbox-parity.md)）。
- **Overlay / 外部通知 / 自更新 / 防睡眠等**：按 [003](003-backlog.md) 的 P1/P2 与 [018](018-global-settings-parity.md)/[020](020-update-parity.md) 分层推进，不在本页 MVP 补齐。

## 与现有文档的关系

- M3 日志、运行状态与汇总已落地。后续日志可读性工作见 [012](012-subtask-log-parity.md)。

- P2、P3 新增 schema、API 或任务类型前，需更新 [001](001-architecture.md) 的 API、配置、任务注册表和错误码目录。
- 小游戏和肉鸽候选数据见[资源接口（二）](023-resource-data-api-parity.md)。编队编号由前端提供固定选项。
- 连接相关缺口（StartUp 内嵌的连接配置、PC 模式、结构化 extras 等）以 `004-connection-settings.md` 为准，本页只保留与本页表单/联动相关的引用。
- 工具箱内 MiniGame 的 Custom 顺序执行、生息演算/卫戍协议表单归 `017-toolbox-parity.md`；`RoguelikeDelayAbortUntilCombatComplete`/脚本钩子/后处理配置归 `018-global-settings-parity.md`；日报归 `019-daily-report.md`；更新归 `020-update-parity.md`。
