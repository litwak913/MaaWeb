# 011 · 一键长草页与 MaaWpfGui 缺口盘点与优先级

> 基准：`MaaWpfGui/Views/UI/TaskQueueView.xaml`、`Views/UserControl/TaskQueue/*`、`ViewModels/UI/TaskQueueViewModel.cs`、`ViewModels/UserControl/TaskQueue/*`；参考实现版本为当前 `~/Repo/MaaAssistantArknights`。
> 现状：`front/src/routes/index.svelte`、`front/src/lib/components/tasks/*`、`front/src/lib/api/tasks.svelte.ts`、`front/src/lib/tasks/param-schema.ts`、`webui/src/tasks/task_registry.cpp`。
> 关联文档：[M3 收尾](archive/010-m3-frontend-wrapup.md)、[日志展示](012-subtask-log-parity.md)、[任务配置与设置页联动](013-task-settings-linkage.md)、[资源接口（一）](archive/014-resource-data-api.md)、[资源接口（二）](023-resource-data-api-parity.md)、[Copilot](016-copilot-parity.md)、[工具箱](017-toolbox-parity.md)、[全局设置](018-global-settings-parity.md)、[作战日报](019-daily-report.md)、[更新](020-update-parity.md)、[后续需求](003-backlog.md)、[连接设置](004-connection-settings.md)、[任务表单缺口审计（2027-01-02）](026-task-form-gap-audit.md)、[统一日程内核（2027-01-02）](027-schedule-kernel.md)。
> 本文是**缺口盘点与优先级排序**，沿用 [M3 前端决策](archive/005-m3-frontend.md)和[项目决策](000-overview.md)。动工前把对应条目移入[当前里程碑](002-mvp.md)并补验收标准；涉及新 API / 配置 schema / 任务类型注册的条目先同步[架构说明](001-architecture.md)。

## 原则

- 差异化优先（D1）：核心闭环（连接 → 编排 → Start/Stop → 实时日志）优先于全功能对齐。
- 能前端单独做的先做；需要后端 schema/API/资源接口的单独标明改动面，不混成前端任务。
- 原版 WPF 中属于工具箱或其它页面的能力（Copilot、生息演算、卫戍协议、仓库/干员识别、教程关等）不进入本页缺口，分别按 [016](016-copilot-parity.md)/[017](017-toolbox-parity.md) 等独立计划处理。
- 显式保存、`squad` 文本输入、移动端堆叠、添加菜单范围等见文末「有意取舍」。

## 优先级总表

| 优先级 | 主题 | 主要改动面 | 说明 |
| --- | --- | --- | --- |
| **P0** | M3 日志流、条目运行状态与汇总 | 前端 WS 消费与快照同步 | 已落地，队列与汇总面板已消费 `active_tasks`、`chains` 和 `summary` |
| **P1** | 队列核心交互：重命名 / 复制 / 单次运行 / 从此处运行 / 全选反选 / 拖拽 / StartUp 唯一性 | 前端 + 配置 schema / 后端运行 API | 高频编排操作；「重命名」需 `TaskEntry.name`，「单次/从此处运行」需部分队列运行 API |
| **P2** | 参数表单完整度：Recruit / Infrast / Fight 下拉与联动、通用表单机制、资源接口、descriptor 补全 | 前端 + `task_registry` / 资源数据接口 / 配置 schema | 把裸数字/自由文本/JSON 文本框替换为 WPF 同款选项与联动 |
| **P3** | 大块跨端能力：PostAction、定时任务、Roguelike 完整表单、OperProgress / SwitchTheme / UserDataUpdate / DepotMaintain、页面辅助（Wait&Stop、时长限制、今日关卡等） | 后端配置/执行器 + 前端 + 资源接口 | 依赖 schema 扩展与新接口，按需拆分立项；日报见 [019](019-daily-report.md)、引导/运行时归 [018](018-global-settings-parity.md)、更新归 [020](020-update-parity.md)、Copilot/工具箱见 [016](016-copilot-parity.md)/[017](017-toolbox-parity.md) |

---

## P0 · M3 日志与运行状态（已完成）

### P0.1 日志流（已落地）

`run-log.svelte.ts` + `log-view.svelte` + `log-card.svelte` + `run-summary.svelte` 已落地，`App.svelte` 与 `debugEvents` 同点位启动日志 store；已通过 Stub 六链 headless 浏览器冒烟（日志渲染、自动跟随/上滚暂停/回底恢复、虚拟列表裁剪），native 真机冒烟归 P0.3。

- [x] `run-log.svelte.ts`：订阅 WS `subtask` / `task_chain` / `completed`，生成渲染条目；环形缓冲 1000；WS 真 online 转移清空重记；App boot 启动（与 `debug-events.svelte.ts` 同点位）。
- [x] `log-view.svelte`：虚拟列表（`@tanstack/svelte-virtual`）；near-bottom 自动跟随 + 用户上滑暂停跟随、回底恢复；level 四色。
- [x] 日志渲染：时间戳 + 按 `kind` 格式化的双语文案；待迁移条目保留参数摘要，`core_event`/未知 kind 回退 `what`/`why` 原文。
- [x] 两处特化：`stage_drops` 掉落统计卡、`recruit_result` 公招标签组合卡（`level>=5` 高亮）。[012](012-subtask-log-parity.md) P2.1 / P2.2 已支持悬停、点击与键盘查看掉落图标及各公招组合的候选干员，P2.3 作战上下文增强待实施。
- [x] 链分节（start / completed / error / stopped + `duration_ms` / `error_kind` / extra 的 `what`、`why`）与 `completed` 汇总卡（`finished_tasks` / `duration_ms` / `chains[]`）。
- [ ] WPF 对照补充：按[日志展示计划](012-subtask-log-parity.md)推进核心六链文案可读性对齐。P1 Fight / StartUp / Recruit、TaskChain 与通用错误已完成，剩余 Infrast / Award / Mall（含 `unknown_task`）；文本/卡片样式切换、下载日志区等属于该计划的非目标。

**验收**：Stub 六链回放日志实时滚动无卡顿；native 真跑 `StartUp → Fight` 能看到掉落卡与链分节；断线重连日志清空重记、会话进度态不跳变。

### P0.2 任务条目状态与运行汇总可视化

`tasksSession.activeTasks` 已通过 3s 轮询刷新，`chains` / `summary` 已从 WS 收集；页面已消费条目运行态与汇总（P0.2 已落地：`tasksSession.entryStatuses` 与 `taskIdToIndex` 对齐 `active_tasks` / WS `task_chain`，运行结束保留状态至下一次 Start 或重载；`queue-item` 状态着色/当前链高亮/禁用与跳过区分；日志面板顶部 `run-summary` 汇总与运行中链进度）。

- [x] 条目状态映射：把 `GET /api/status.active_tasks` 的 `index` ↔ 队列条目对齐，展示 `pending / running / completed / error / stopped` 状态（列表着色/标记对齐 WPF：进行中蓝、完成绿、错误红、跳过灰）；另含 `idle` 与运行期 `skipped`。
- [x] 运行中当前链与条目的对应高亮；完成/错误后保留状态直到下一次 Start 或重新加载（`task_chain` 首帧早于 `active_tasks` 时立即补拉快照，并按启用顺序兜底映射）。
- [x] 汇总展示组件 `run-summary`（日志面板顶部消费 `summary` / `chains`，运行中显示链进度；Stop 路径不伪造 completed，`summary` 保持 `null`）。
- [x] 禁用条目（`enabled=false`）与跳过条目的视觉区分：禁用为持久配置态标记（复选框 + 虚线「禁用」），跳过为运行态灰色徽标/降低透明度。
- [x] 反馈补强：运行中热更参数后的本地反馈与 `live_indices` toast 已有；保存替换队列时保持条目状态不变，不与状态/日志冲突。

**验收**：Stub 已验证队列条目随 `task_chain` 与 `active_tasks` 更新；自然完成显示汇总卡，Stop 后状态收敛为 stopped 且无 completed 卡。

### P0.3 M3 收尾与文档同步（对应 [010](archive/010-m3-frontend-wrapup.md)）

- [x] 前端类型检查、双语词典检查、生产构建和 CTest 通过，见 [010](archive/010-m3-frontend-wrapup.md)。
- [x] Stub 全流程通过，Native 已验证部分链。详见 [冒烟记录](archive/010-m3-frontend-wrapup.md)，剩余真机验证由 [002](002-mvp.md) 跟踪。
- [x] 同步 [001](001-architecture.md)（front 模块结构/运行态同步/`stopped` 枚举）、[002](002-mvp.md)（勾选 M3 前端）、[003](003-backlog.md)（Roguelike 分队下拉、`Fight.stage` 随资源热更、日志回放/截图归属对齐）。

---

## P1 · 队列核心交互（高频，先于表单细化）

### P1.1 重命名 / 复制任务

- [x] **任务自定义名称**（需后端 + schema）：`TaskEntry` 增加可选 `name`（或等价字段），配置/`PUT /api/tasks`/`task_registry` 校验与规范化同步；队列展示优先显示自定义名，无名称回退类型标签（对齐 WPF `NameOrTaskType`）。
- [x] **重命名 UI**：条目上下文菜单/悬停按钮入口 + 输入弹窗（或内联编辑）；空名回退类型名；持久化走现有保存流程（dirty + Save）。
- [x] **复制任务**：复制 `type`、`enabled`、`params`（深拷贝），默认命名 `原名 (2)` 递增；插入到原条目后并选中；运行中禁用（结构锁定）。
- [x] **StartUp 唯一性**：已有 `StartUp` 时添加菜单禁用该项、复制入口禁用（对齐 WPF `StartUpTaskCount < 1`）；后端在 `PUT /api/tasks` 可加非致命校验或依赖前端（实现时定，写入 [001](001-architecture.md) 校验表）。

**验收**：重命名后刷新/重连仍保留；复制出的任务参数独立修改互不影响；第二个 `StartUp` 无法通过菜单/复制添加。

> 实施记录：运行中重命名与复制一并锁定，后端 `same_queue_structure` 将 `name` 纳入比较（改名返回 `409 task_structure_locked`）；`StartUp` 唯一性仅前端添加/复制约束，后端保持宽容以兼容历史配置；WPF `CopyTask` 实际固定拼 ` (2)`，这里按本文递增并避免 `(2) (2)`。

### P1.2 单次运行 / 从此处运行

- [x] **后端运行 API 扩展**（[001](001-architecture.md) 已同步）：`POST /api/start` 可选 body `{ mode: "all"|"once"|"from_here", index }`；语义对齐 WPF：
  - `RunOnce`：只运行该条目（即使 `enabled=false`，使用当前参数，不落盘修改其他条目）；
  - `RunFromHere`：从该条目起按原顺序运行后续启用条目（跳过禁用项）。
- [x] 前端队列右键菜单（对齐 WPF 顺序：单次运行 / 从此处运行 / 上移 / 下移 / 复制 / 重命名 / 删除）；运行/启动中禁用；新增 `invalid_start_request` 同步 [001](001-architecture.md) / error-message.ts，越界复用 `task_not_found`。
- [x] 运行态与日志/汇总按子集条目正确推导 `finished_tasks` / `active_tasks`（`#runIndices` 选区驱动状态初始化与 task_id 兜底映射）。

**验收**：Stub 下 RunOnce 仅执行选中条目且不改配置 `enabled`；RunFromHere 跳过前面条目与禁用项；运行结束日志/汇总与 WPF 语义一致。

### P1.3 批量选择 / 拖拽排序 / 条目操作完善

- [x] **全选 / 反选**：批量设置 `enabled`（WPF `SelectAll` / `InverseSelected`）；是否需要 WPF 的「反选模式可切换」可暂不做，先提供全选/反选两个动作。
  > 实施记录：工具条与 WPF 对齐——队列列表下方并排「新建（+ 下拉菜单）/ 全选 / 反选」三按钮，运行中锁定；仅修改实际变化条目并重置其条目运行态为 idle；不照搬 WPF 跳过 Roguelike/Custom 的例外（MaaWeb 全部任务都由 `enabled` 控制）；未引入 WPF 的 `InverseMode` 可切换/清空模式。`tasksSession.selectAllEnabled()` / `invertEnabled()`。
- [x] **行内操作对齐 WPF**：hover/聚焦区只保留复制/重命名/删除（齿轮常驻），上移/下移不再占用行内按钮，统一收进右键菜单，避免窄队列栏拥挤。
- [x] **拖拽排序**：队列条目支持原生 drag-drop 重排（带落点指示线，运行中锁定）；右键菜单上下移作为触屏/无拖拽备选，`tasksSession.reorderTask` 同步维护选中项与条目状态。
- [x] **条目上下文菜单补全**：上移、下移、复制、重命名、删除已齐；单次运行、从此处运行随 P1.2 补入（对齐 WPF 右键菜单顺序）。
- [ ] **启用三态（可选，低优先）**：是否移植 WPF `IsEnable=null`（按全局设置/不落盘）与 `MainTasksInvertNullFunction`；涉及 config schema 与后端校验，若决定不做则在 [003](003-backlog.md) 明确记录为非目标。

**验收**：批量启停与拖拽后保存/刷新一致；运行中所有结构操作被锁定；右键菜单项按状态正确启用/禁用。

---

## P2 · 参数表单完整度（优先 Recruit / Infrast / Fight）

### P2.0 通用表单机制与 descriptor 补全

- [x] **「常规设置 / 高级设置」分区**：descriptor 增字段分组元数据（或前端维护分组表），页面按 WPF 语义用 Tabs 切换常规/高级项；无高级字段的任务保留并禁用高级 Tab，切换条目重置回常规。
- [x] **字段联动/显隐**：建立 descriptor 驱动的 `depends_on` / 条件规则（或前端按 `(type, field)` 注册联动表），至少覆盖 Recruit / Infrast / Fight / Mall / Roguelike 的主要依赖（见各节）。
- [x] **Tooltip / 帮助文案**：为现有字段补 WPF `.Tip` 文案的 i18n 键（优先高危/反直觉字段：`DrGrandet`、`threshold`、`force_refresh`、`reserve_max_credit`、`collectible_mode_*`、`fiammetta_targets` 等）。
- [x] **非空 descriptor 的原始 JSON 逃生口**：对 `fields` 非空的任务类型提供「高级：编辑原始 JSON」入口，避免 descriptor 漏字段时完全不可编辑（并保持校验）。
- [x] **descriptor 漏字段补齐**（`webui/src/tasks/task_registry.cpp`，先同步 [001](001-architecture.md)）：
  - [x] `Recruit.preserve_tags`（string_array；前端补标签多选，`skip_robot` 标为弃用）。
  - [x] `Roguelike` 缺失的核心参数：`investment_with_more_score`、`core_char`、`core_char_list`、`use_support`、`collectible_mode_roles`、`collectible_mode_core_char_list`，以及 WPF 当前发送的 `blackflow_*` / `start_with_seed` / `seed` / `stop_at_max_level` / `stop_when_investment_full` 等（按 WPF 实际序列化清单核对）。
  - [x] 枚举化：`Recruit.extra_tags_mode` 补 values 与文案；`Infrast.drones` 改为 enum（对齐 core 合法取值）；`Roguelike.mode` / `difficulty` 提供可选值与展示。
  - [x] `Mall.formation_index` 沿用 WPF 固定的“当前编队”0 与 1–4 编队编号，不新增编队资源接口；表单仍需把裸数字改为下拉。
- [ ] **最新 WPF 序列化对账（pull 后必做）**：按当前 `MaaWpfGui/Models/AsstTasks/*` 与 `Configuration/Single/MaaTask/*` 重新核对 descriptor 与字段类型/默认值/运行中可编辑性：
  - `Award`：新增月度兑换字段（见 P2.4）；
  - [x] `Recruit`：GUI 开关、星级时间、Tag 规范化、派生字段与运行中改参已核对，见 P2.1；
  - [x] `Fight` 已核对关卡归一化、GUI 偏好与 core 字段分离、启停和运行中改参，见 P2.3。
  - `Roguelike`：核对最新 `RoguelikeTask`/`AsstRoguelikeTask` 字段（`StartingOpers` 数组、`FindPlaytimeTarget`、BlackFlow 结局/快进/开局动物、Sami 密文板、`stop_at_final_boss`/`stop_when_deposit_full`/`stop_when_level_max`、`start_with_seed`/`seed` 等），不沿用旧清单；
  - `DepotMaintain`/`UserDataUpdate` 字段按 P3.4 当前 WPF 配置对账。
- [ ] **资源/数据接口**（需后端或配置提供；已落地接口与新增接口拆分见[资源接口（二）](023-resource-data-api-parity.md)）：
  - [x] 关卡清单与今日开放/过期状态、活动到期信息：`GET /api/resources/stages` 常驻骨架 + `stages.json` 元数据 + `StageActivityV2` 联网/缓存、活动状态与 `resourceCollection` 联动已于 2026-12-30 在 daemon 落地（014）。P2.3 已接入动态关卡目录。
  - [x] 材料清单与图标、仓库库存：`GET /api/resources/items`、`GET /api/resources/items/{id}/icon`、`GET /api/depot` 与单次识别已落地。Debug → 材料与仓库可试算目标库存缺口，见 [001](001-architecture.md#物品目录与仓库库存)。Fight 表单见 P2.3，同轮掉落增量回写另列待办。
  - [x] 公招 Tag 字典（用于优先级/保留标签多选）：`GET /api/resources/recruit-tags` 已落地（[001](001-architecture.md) 契约已同步，2026-12-29）；前端选择器见 P2.1；
  - [x] 干员列表与头像：`GET /api/resources/operators` 和 `GET /api/resources/operators/{id}/avatar` 已落地，支持在 Debug → 干员资源测试，见 [001](001-architecture.md#干员目录与头像)。培养计划、Roguelike 开局干员、Fiammetta 目标的候选限制与表单接入分别归 P3.4、P3.3、P2.2；
  - [ ] 动态小游戏目录、基建方案目录/详情/导入、肉鸽主题与开局候选聚合见[资源接口（二）](023-resource-data-api-parity.md)。编队编号和 SwitchTheme 主题名经审计不需要后端列表接口。
    - [x] 基建方案目录、详情与导入（`GET/POST /api/resources/infrast-plans`、`GET /api/resources/infrast-plans/{id}`）与 `Infrast.filename` 逻辑 ID 联动已于 2027-01-02 在 daemon 落地，契约见 [001](001-architecture.md#基建方案目录与导入)；前端方案下拉与导入入口见 P2.2。

> 实施记录：展示/联动元数据放前端 `param-layout.ts`（`(type, field)` 注册表），descriptor 只保留数据形态与校验事实；新增常规设置/高级设置 Tabs 分区（替换原高级折叠区；无高级字段时保留并禁用高级 Tab、条目切换回常规、错误分区自动跳转并在 Tab 上计错）、联动显隐/禁用、tooltip 图标及非空 descriptor 的「高级：编辑原始 JSON」折叠区（复用 `RawParamsEditor`，收进高级 Tab，无高级 Tab 时回退到常规 Tab）。新增 descriptor 字段：`Recruit.preserve_tags`；`Roguelike` 补 `roles`、`core_char`、`use_support`、`core_char_list`、`stop_at_max_level`、`investment_with_more_score`、`investments_count`、`stop_when_investment_full`、`use_nonfriend_support`、`collectible_mode_start_list`、`collectible_mode_roles`、`collectible_mode_core_char_list`、`expected_collapsal_paradigms`、`monthly_squad_auto_iterate`、`monthly_squad_check_comms`、`deep_exploration_auto_iterate`、`start_with_seed`、`blackflow_strategy`、`blackflow_start_animals`、`blackflow_start_rewards`、`blackflow_start_utopia`、`blackflow_start_reward_priority`。核对结论：core 只有 `start_with_seed`（无 `seed` 参数）；`blackflow_cultivation_target` / `blackflow_diagnostics` 等当前 WPF 不发送，仍可经原始 JSON 透传。`Recruit.extra_tags_mode` / `Infrast.drones` / `Roguelike.mode` 严格枚举校验（旧配置非法值会以 `invalid_field` 提示并可在表单中改选，不静默迁移）；`Roguelike.difficulty` 保持 int，由前端按主题静态最大难度表生成 Select；`Roguelike.mode` 前端按主题过滤候选项（保留当前旧值回显）；`Mall.formation_index` 保留数字输入。tooltip 复用 WPF `.Tip`（含 `{key=}` 引用闭环），WPF 无说明的高危字段补 `Web.Task.Help.*`。

> `GET /api/resources/recruit-tags` 已落地，契约与外服 `first_tags` 限制见[公招 Tag 词典](001-architecture.md#公招-tag-词典)。浏览器按 `i18n.getLocale()` 选择 `labels`。

**验收**：主要任务面板不再出现需要用户手记 core 常量的自由文本/裸 JSON；字段有分组、说明与必要联动；descriptor 与 WPF 发送参数清单对齐（差异有文档说明）。

### P2.1 Recruit 自动公招

**序列化核对（2026-12-30，MaaAssistantArknights `0e0b59cabc`）**：对照 `RecruitTask.cs`、`RecruitTaskUserControl.xaml`、`RecruitTaskUserControlModel.cs`、`AsstRecruitTask.Serialize()`、`RecruitTagHelper` 与 core 的 `RecruitTask::set_params` / `AutoRecruitTask`。WPF 18 个可能发送的顶层键全部由 core 读取。MaaWeb descriptor 覆盖其中 17 个及弃用的 `skip_robot`；`server` 由 daemon 派生。所有描述符均允许尝试热更新，实际生效时间取决于 core 执行进度。

| 已核对项 | WPF / core 语义与 MaaWeb 处理 |
| --- | --- |
| `select`、`confirm` | 新建 `[4]`、`[3,4]`。3 星只加到 `confirm`，4–6 星同时加入两组。两组均必填，允许空数字数组。6 星只能在配置或原始 JSON 开启，表单可关闭。旧自定义组合仅改勾选的星级。 |
| `recruitment_time`、`set_time` | `"3"` 至 `"6"` 均默认 540 分钟；3/4 星按自动确认启用，1:00–9:00，步长 10 分钟；5/6 星界面固定 9:00。core 接受自定义分钟，历史值保留并提示。WPF 队列固定 `set_time:true`，Web 高级设置可关闭。 |
| `times`、`refresh`、`force_refresh` | 新建 `4`、`true`、`true`；存量缺省遵循 core 的 `0`、`false`、`true`。次数最小 0，关闭刷新时禁用强制刷新。倾向 Tag 不阻止 3 星刷新。 |
| `expedite`、`expedite_times` | WPF 勾选仅本轮有效（`UseExpedited` 为 `[JsonIgnore]`，运行结束后复位），开启时发送 `expedite_times=times`。MaaWeb 已对齐一次性语义：`params.expedite` 不落盘（新任务不含、规范化移除旧值），前端会话级勾选经 `POST /api/start` 的 `recruit_expedite_once` 按选区注入，`active_tasks[].expedite_once` 回显且热更新/回滚继续携带；`expedite_times` 仍为独立兼容字段，序列化差异留 [026 P2.2](026-task-form-gap-audit.md)。当前 core 读取但未使用该次数限额。 |
| `extra_tags_mode`、`first_tags`、`preserve_tags` | 策略下拉保留数字 `0/1/2`。倾向从 `prefer_tag_ids` 取 `client_name`；保留从全部 `tags` 取中文 `id`。展示按 `labels[getLocale()]`，词典不可用可重试。未匹配的旧值原样回显；只有编辑多选时才 trim、去空白项、区分大小写保序去重。`preserve_tags` 即使为空也优先于 `skip_robot`，后者隐藏并在编辑保留项时移除。 |
| `level3_recruitment_permit_reserve` | 仅勾选 3 星确认时可编辑，初始关闭，开启默认 8，步进 1–999。取消 3 星确认仅禁用控件，保留当前参数。 |
| `PreferTagEnabled`、`PreserveTagEnabled`、`Level3RecruitmentPermitReserveEnabled` | 仅 GUI 使用。倾向默认开启且列表为空；保留默认关闭，初次启用预选「支援机械」。关闭后 `params` 分别为 `[]`、`[]`、`0`，原值存入条目级 `gui.recruit`，详见 [001](001-architecture.md#任务级-gui-状态与自动公招)。 |
| `report_to_penguin`、`penguin_id`、`report_to_yituliu`、`yituliu_id`、`server` | WPF 从设置读取上报开关、按开关发送 ID；Web 暂保留任务级开关与 ID（含关闭时的已存值），迁移归 [013 S3](013-task-settings-linkage.md)。服务器按全局客户端注入。 |

- [x] 常规设置星级与时间、策略下拉、两类 Tag 搜索多选与开关、许可保留步进、联动和双语说明。
- [x] 加急许可改为仅本轮生效（2027-01-02，[026 P1.3](026-task-form-gap-audit.md)）：持久化 `expedite` 移除并兼容清理旧配置，前端会话级一次性勾选经 `POST /api/start` 注入，自动连接/热更新/回滚保持本轮值。
- [x] Stub 浏览器验证保存回读、复制、跨刷新恢复、旧值、词典降级、移动端和运行中改参；Native 契约测试覆盖追加、改为空数组和清除保留值。
- [ ] Native 真机运行中改参与下次启动实际效果归 [002](002-mvp.md) 跟踪。外服 `first_tags` 匹配依赖 global 资源加载。

### P2.2 Infrast 基建换班

> 已修复（2027-01-02）：`front/src/lib/tasks/param-layout.ts` 与 `param-schema.ts` 的 Infrast `mode` 常量已对齐 core/WPF（`10000 = Custom`、`20000 = Rotation`）；daemon 与前端均按 core 语义校验 `filename` / `plan_index`。基建方案错误码与 `Web.Error.TaskReason.*` 新 reason 文案也已登记到 `error-message.ts` 与 i18n。

- [x] **自定义基建方案**：方案下拉（内置列表 + 已导入文件）、导入入口（文件选择或粘贴 JSON，替代路径输入——daemon 只接受逻辑 ID，受控目录外路径会被拒绝）、打开生成器链接、`plan_index`/`filename` 联动校验；替换裸 `filename`/`plan_index` 输入。后端已提供 `GET /api/resources/infrast-plans`、`GET /api/resources/infrast-plans/{id}` 与 `POST /api/resources/infrast-plans`，`filename` 保存逻辑 ID、`plan_index` 严格 `0..n-1`，契约见 [001](001-architecture.md#基建方案目录与导入)。
- [x] **无人机用途**：descriptor 已是枚举下拉（P2.0），本轮补自定义模式禁用与「不生效」说明、新建条目默认 `Money`（对齐 WPF）。
- [x] **模式联动**：按 `mode`（Normal/Rotation/Custom）切换方案区块、无人机、阈值、菲亚梅塔与跨设施组合；Rotation 补要求提示与被 core 跳过的房间标注。
- [x] **设施选择增强**：全选 / 清空；Normal 固定顺序且不提供排序（core 只看启用集合），Rotation/Custom 整表顺序编辑（每行上移/下移 + 执行顺序徽章）。完整房间表存 `gui.infrast.rooms`，`params.facility` 由其启用项按序投影，模式切换不丢自定义顺序；拖拽排序未做（保留按钮，触屏可用）。
- [x] **Fiammetta 目标**：三个槽位下拉镜像 WPF，第一槽必选、后两槽含「无」（`Infrast.Fiammetta.Target.None`），候选固定为 core `SupportedFiammettaTargets` 的 12 人，未知存量值原样回显；阈值改为 0–100 百分比滑块（params 仍存小数）。未接干员目录头像：core 只认这 12 个名字，目录筛选无收益。
- [x] **每周排班**：前端表单 + `gui.infrast.use_weekly_schedule` / `weekly_schedule` 存储，界面明示「暂未在启动时生效」；daemon 侧按星期跳过与日志仍待做（见下）。
- [x] 高级项说明与仅 Normal 生效提示：非常规模式隐藏菲亚梅塔与四个跨设施组合，并给出「仅常规模式生效」说明。

**验收**：三种模式切换下字段正确显隐；自定义方案可从列表选择并回显；设施顺序保存/回读不变；未知/错误方案名有明确校验错误。

> 实施记录（2027-01-02）：新增 `lib/api/infrast-plans.svelte.ts`（目录/导入会话）、`lib/tasks/infrast-params.ts`（房间表、方案选择与自动解析、阈值百分比、菲亚梅塔清单、新建默认值）与 `components/tasks/infrast-{form,plan-field,facility-field,fiammetta-field,import-dialog}.svelte`；`param-form` 在常规/高级页签渲染专用表单（镜像 Fight），原 `param-facility-field` 与 `fight-help` 分别由 `infrast-facility-field` 与通用 `param-help` 取代。与 WPF 的差异：①常规模式写固定展示顺序且不提供排序（core 不敏感）；②WPF 的 `PlanSelect = -1` 时间轮换由前端在保存与启动前按 `period` 解析为具体 `plan_index`（无命中回落首项），daemon 不实现 `-1`（[023](023-resource-data-api-parity.md) 已定）；③方案完成后自动轮换（WPF `IncreaseCustomInfrastPlanIndex`）未做，属 [P2.5](#p25-任务级-gui-状态与执行记录cleartaskdata) 回写；④自定义方案改用导入而非本地路径（Web 端读不到 daemon 主机文件，daemon 亦拒绝越权路径）。原始 JSON 改写 `facility` 后由 `setParams` 重建 `rooms`，未知 `filename` 显示为占位项并由预检阻断保存。`gui.infrast` 语义见 [001](001-architecture.md#任务级-gui-状态与自动公招)。
>
> 补充修复（2027-01-02）：①自定义模式 `filename` 缺失、未知方案与 `plan_index` 类型/越界错误已并入 `param-form` 的 `issues`/Tab 错误计数与内联字段错误，顶部错误改用本地化字段标签；②缺字段旧条目的 `drones` / `dorm_*` / `replenish` 等按 WPF 初值在前端加载与原始 JSON 写入后补齐（`descriptor` 默认值同步对齐），避免表单回显与 core 缺省不一致；③菲亚梅塔恢复目标改为第一槽必选、后两槽可选「无」的三槽位下拉，并补 `Infrast.Fiammetta.Target.None` 文案。

> 待办：daemon 侧每周排班跳过与 `Infrast.SkippedWeeklySchedule` 日志（需任务级 GUI 字段 + 启动预检 + 运行中锁定）；方案完成后自动轮换与远程控制回写（[P2.5](#p25-任务级-gui-状态与执行记录cleartaskdata)）；设施拖拽排序（可选）。其中每周排班跳过与方案时段 daemon 解析由 [027](027-schedule-kernel.md) P1 覆盖（已推翻 [023](023-resource-data-api-parity.md) 的前端解析决定，见 [000](000-overview.md) D27）。

> 验收记录（2027-01-02）：Native daemon（`--core-dir ~/maarel`，MaaCore v6.24.0-beta.2）curl 冒烟覆盖方案列表/详情/导入（`201` / `invalid_infrast_plan` / `invalid_infrast_filename` / `413` / `invalid_json`）、`PUT /api/tasks` 的越界/未知/越权/旧绝对路径迁移与非自定义模式免校验、`gui.infrast` 透传、`POST /api/start` 预检 `409 infrast_plan_unavailable`；Chromium（Playwright）35 项断言覆盖三模式显隐、方案下拉、导入后自动选中、时间轮换解析（命中当前时间段得 `plan_index=1`）、房间表派生与顺序保留、未知方案阻断保存、原始 JSON 重建房间表；`MAAWEB_TEST_CORE_DIR=~/maarel ctest -R maaweb-native-tests` 通过。真机执行基建换班未在本轮重复（[002](002-mvp.md) 已记录六链真机验证）。

### P2.3 Fight 理智作战

2026-12-31 对照 MaaAssistantArknights `0e0b59cabc` 的 `FightTask`、`AsstFightTask`、`StageManager` 与 `FightTaskUserControl` 实现常规和高级设置。字段与启动契约见 [001](001-architecture.md#理智作战011-p23)。

- [x] **关卡数据与选择器**接入 [014](archive/014-resource-data-api.md) 的关卡目录，显示开放状态并可隐藏不可用项。下拉模式将旧版 CE-6、LS-6、CA-5、AP-5、SK-5 迁移为自动选关，手动模式保留编号。
- [x] **备选关卡计划**支持增删、拖拽和按钮排序。主关与 `gui.fight.stage_plan` 首项同步。按顺序选首个可用关，默认忽略过期项，显式选择「当前/上次」才在下拉关卡过期时回退。
- [x] **每周排班**按客户端游戏日判断。单次、从此处和整队启动均遵守排班。跳过原因写入实时日志，实际执行条目沿用原队列下标。
- [x] **时效药品**支持独立设置临期天数。首个进行中的活动剩余不足 48 小时时，可使用当周过期药剂，与普通临期天数取较大值。
- [x] **指定掉落物**支持图标、名称和 ID 搜索、指定数量或目标库存。启动时按客户端和 core 模式读取库存，缺快照或已达标则跳过。原始 JSON 可编辑多材料，切换为单材料前要求确认。
- [x] **剿灭与高级项**支持自定剿灭、代理倍率与隐藏开关、药剂和次数限制。新启用源石默认仅本轮有效，持久启用需确认，旧配置正数保持生效。表单启用源石时药剂锁定为 999，关闭后恢复。
- [x] **提示区**展示今日开放的资源关与芯片关、活动剩余时间、预计选关、仓库同步时间和实际缺口。

**验收进度**见 [002](002-mvp.md)。已用 Stub 和 Chromium 验证表单、保存回读、启动及跳过日志。Native 离线契约已验证 1-7 的实际生成参数可追加、更新和清空，真机作战待验。

**后续待办** 另行评估将同轮已获得的掉落物增量计入后续任务库存。当前同一轮所有目标均使用启动时的仓库快照。

### P2.4 Mall / Award / StartUp

- [ ] **Mall**：`formation_index` 改为 WPF 固定范围的编队下拉（当前编队 0、编队 1–4，不新增后端列表接口）；访好友与信用作战的「仅一次/天」开关及任务级存储（WPF GUI 编排字段 `CreditFightLastTime`/`VisitFriendsLastTime`，不发送 core）；`credit_fight` → 编队控件的联动启用；优先列表/黑名单（`first_list`/`blacklist` 编辑与默认值）、`OnlyBuyDiscount`/`ReserveMaxCredit`/`ShoppingIgnoreBlackListWhenFull` 等已有字段的联动与 tooltip；接收室提示块；tooltip 补全。
- [ ] **Award**：对齐上游 `AwardTask`/`AsstAwardTask`：
  - 基础：`award`/`mail`/`recruit`（标签修正为「每日免费单抽」）/`orundum`/`mining`/`specialaccess`/`signinevent`；
  - **凭证交易所月度兑换**：绿票商店（`green_ticket_store` + 第一层全部购买 `green_ticket_floor1` + 第二层寻访凭证 `green_ticket_floor2_headhunting_permit` + 招聘许可 `green_ticket_floor2_recruitment_permit`）、黄票商店（`yellow_ticket_store` + 寻访凭证 `yellow_ticket_headhunting_permit` + 模组数据块 `yellow_ticket_module_data_block`）、红票商店（`red_ticket_store` + 模组数据块 `red_ticket_module_data_block`）；**core 只读取 6 个键**（`green_ticket_floor1`、`green_ticket_floor2_headhunting_permit`、`green_ticket_floor2_recruitment_permit`、`yellow_ticket_headhunting_permit`、`yellow_ticket_module_data_block`、`red_ticket_module_data_block`），三个 `*_ticket_store` 总开关与 `*LastDate` 属 GUI 状态、**不发送 core**（[026](026-task-form-gap-audit.md) P2.5 已记录该修正）；月度字段运行中不可改，descriptor 须标 `runtime_editable=false`；月度记录与参数门控由 [027](027-schedule-kernel.md) P2 覆盖；
  - **任务级月度完成记录**：`Green/Yellow/RedTicketStoreLastDate` 存于任务 GUI 状态（见 P2.5），当月完成后续跳过；修改绿票子选项/复制任务清空记录；远程控制按任务 ID 回写（见 [018](018-global-settings-parity.md) G5）；
  - descriptor/表单更新与 [001](001-architecture.md) 同步，并补 i18n。
- [ ] **StartUp**：账号切换/账号名/是否启动客户端保留为任务参数；[013](013-task-settings-linkage.md) S1 已落地全局客户端类型与 `client_type`/`server` 派生注入，S2 已落地账号切换开关（`gui.startup.account_switch_enabled`）、按客户端/PC 门控、`account_name` 规范化与迁移（2027-01-02，[026 P1.4](026-task-form-gap-audit.md) 关闭）。剩余手动「立即切换」入口（若后端提供触发能力）与运行中锁定差异见 [026 P2.7](026-task-form-gap-audit.md)（不重复做连接页能力，缺口归 [004](004-connection-settings.md)）。

### P2.5 任务级 GUI 状态与执行记录（ClearTaskData）

MaaWeb 将 core 参数放在 `task_queue[].params`，界面偏好放在条目级 `gui`。Award 月度记录、Mall 每日记录还需要定义复制清空和远程控制回写规则：

> 2027-01-02：本节由 [027](027-schedule-kernel.md) 统一覆盖（记录形态与游戏历键、daemon 独占写、复制/导入清空、事件写回、与 `PUT /api/tasks` 的并发策略），落地后把下列条目改为已勾选。远程控制按 task ID 回写仍归 [018](018-global-settings-parity.md) G5。

- [x] **数据模型**：P2.1 已引入可选 `task_queue[].gui`，先支持公招偏好，契约见 [001](001-architecture.md#任务级-gui-状态与自动公招)。后续执行记录需独立于可复制的偏好。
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
- [x] **SwitchTheme 更换主题**：主题名列表编辑（增删/占位提示）替代原始 JSON。
  > 实施记录：descriptor 补 `SwitchTheme.themes`（`string_array`，非必填，默认 `[]`，运行中不支持热更），`validate_task_entry` 为缺失 `themes` 的旧配置/新条目补 `[]` 以兼容 core `set_params` 强制要求；前端新增 `param-themes-field.svelte` 特化渲染器（`SPECIALIZED_RENDERERS["SwitchTheme.themes"]`），复用 WPF 键 `TaskQueue.SwitchTheme.Add` / `Placeholder` / `ThemeName.Tip` 与 label tooltip；本地保留空白草稿行，对外 `onchange` 只同步 trim 后非空字符串（不去重，重复项保留随机权重）；空列表不拦截保存/启动，由 core 跳过并回调 `SwitchThemeSkipped`（而非 WPF GUI 层跳过入队），常规 Tab 底部保留原始 JSON 逃生口，删除按钮常驻以适配触屏。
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
- P1 的 `name` / 部分队列运行 API、P2.0 的 descriptor 与配置扩展、P2.5 任务 GUI 状态、P3.1/P3.2 的 schema 扩展，落地前需更新 `001-architecture.md` 的 API、配置与任务注册表章节及错误码目录。
- 剩余编队等资源接口与 [017](017-toolbox-parity.md) 合并评估，避免重复立项（关卡/活动切片 014 已完成并归档）。
- 连接相关缺口（StartUp 内嵌的连接配置、PC 模式、结构化 extras 等）以 `004-connection-settings.md` 为准，本页只保留与本页表单/联动相关的引用。
- 工具箱内 MiniGame 的 Custom 顺序执行、生息演算/卫戍协议表单归 `017-toolbox-parity.md`；`RoguelikeDelayAbortUntilCombatComplete`/脚本钩子/后处理配置归 `018-global-settings-parity.md`；日报归 `019-daily-report.md`；更新归 `020-update-parity.md`。
