# 012 · 一键长草日志展示与 WPF 的核心可读性对齐

> 基准：`MaaWpfGui/Views/UI/TaskQueueView.xaml`、`Main/AsstProxy.cs`（`ProcSubTask*`）、`ViewModels/UserControl/TaskQueue/*.Callback.cs`、`Constants/UILogColor.cs`；现状：`webui/src/bus/event_normalizer.cpp`、`front/src/lib/api/run-log.svelte.ts`、`front/src/lib/components/tasks/log-card.svelte`、`front/src/lib/components/tasks/run-summary.svelte`。
> 关联：[M3 前端日志决策](archive/005-m3-frontend.md)、[WS 事件契约](001-architecture.md)、[任务队列对齐计划](011-taskqueue-parity.md) P0.1。
> 本文只覆盖「一键长草」页 `sub_task` 日志的**可读性对齐**，不是 WPF 展示形态的逐项移植。

## 结论与边界

目标：核心六链（`StartUp → Fight → Award → Mall → Infrast → Recruit`）的日志读起来接近 WPF 的人类可读文案，常见事件不再以原始参数键值作为主要信息；保留 front 现有虚拟列表、统一四档 level、单一渲染体系。

非目标（明确不对齐，避免重复立项）：

- **卡片分组**（`LogCardItemViewModel`、起止时间、`LogCardSplitMode`）与**游戏截图缩略图**
- **纯文本 / 卡片两种日志样式切换**（`UseCardLog`）
- **WPF 细粒度颜色体系、Bold、Toast / 成就 / 通知联动**
- **移除虚拟滚动或 1000 条环形缓冲**（Web 端保留）
- **依赖悬停才能阅读的摘要**：掉落统计与首个公招组合始终在卡面可读，P2 详情仅补充图标和候选信息
- **WPF 所有分支逐条移植**：肉鸽、Copilot、活动、弹窗、资源损坏流程等仍按 [003](003-backlog.md) / 各自计划，不进入本页日志流
- **依赖前端收到完整事件序列的摘要**：WS 允许丢帧与中途加入。P2.3 仅在 daemon 能提供可靠上下文时增强，保留单条事件的降级文案

原则：

- 保持 WS 归一化契约与 `kind + params` 结构化负载；**不在后端拼自然语言文案**，由前端按 `kind` 格式化并使用 i18n（D21，复用 WPF 键名/译文概念）。
- 未知 kind 与 `core_event` 继续显示 `what`/`why` 原文，确保新增 core 事件可见。
- 仅当某类文案必须依赖后端未提供的字段时，才增补 `EventNormalizer` 的精选 kind / params，并同步归一化测试与 `001-architecture.md` 契约；不因展示随意扩展 WS 负载。
- 列表类内容（标签、材料、产物）允许多行 / 分行展示；图标、徽标沿用 front 现有组件语言。

## 对齐清单

### P1 · 核心六链文案与字段可读化

目标：已归一化的常见 kind 不再显示 `task: StartButton2 · exec_times: 1` 这类原始字段；关键事件都有本地化完整句/列表。

**Fight / StartUp**

- [x] `mission_started`：用 `exec_times` 展示开始行动的轮次，避免连战时与已完成作战次数混淆。理智与连战信息由各自的事件独立展示，兼容丢帧和 Stub / Native 事件顺序差异。
- [x] `sanity_before_stage`、`fight_times`：展示当前/上限理智、已完成次数、本轮次数与整轮预计消耗。`finished` 时只显示已完成次数与结束提示；WPF「次数未用完」告警依赖任务配置上限，留 P2。
- [x] `stone_used`：对齐 WPF「已使用源石 n 次」（消费 `exec_times` 并格式化，不裸显 `task`）。
- [x] `battle_started`、`acting_command_error`、`mission_failed_stop`、`game_drop`：隐藏 ProcessTask 参数，明确代理失败次数达限、掉线停止等原因。
- [x] `stage_drops`：按新增量、累计量依次降序，保留空掉落与家具翻译；仅显示正数 `cur_times`，补充每周剿灭进度文案。
- [x] `drops_recognition_error`、`check_stage_invalid`、`penguin_upload_skipped`：映射 WPF `GetLocalizedWhy` 及 Core 的 `drop recognition error`、`stage without reward`，未知原因原样显示。
- [x] `start_game_failed`、`stop_game_failed`：复用 WPF 错误文案，有 `why` 时附原因。

**Recruit**

- [x] `recruit_tags_detected`、`recruit_tags_selected`：按回调顺序逐项显示标签徽标；空列表分别提示识别错误、无选择。
- [x] `recruit_support_operator`、`recruit_tags_refreshed`、`recruit_no_permit`、`recruit_permit_reserved`、`recruit_permit_count_failed`：展示助战干员、槽位刷新次数、无许可时是否继续刷新、剩余许可数及跳过 3 星招募的原因。`not_enough_staff` 来自基建，有设施信息时附设施名与序号。
- [x] `recruit_result`：按 `level` 显示星级，5 星及以上高亮。Native 取对应的 `result[0].tags`，顶层 `tags` 是全部识别项；Stub 沿用扁平 `tags` / `opers`。实际选择另见 `recruit_tags_selected`。
- [x] `recruit_special_tag`、`recruit_preserved_tag`、`recruit_robot_tag`：仅展示命中的 `tag`；`recruit_refresh_confirmed`、`recruit_confirmed` 隐藏 ProcessTask 参数。
- [x] `recruit_error`：`why` 复用 WPF `GetLocalizedWhy` 映射，未知原因原样显示。

**Infrast / Award / Mall**

- [x] `enter_facility`：本地化设施名，零基 `index` 加一并补足两位，如「当前设施: 贸易站 03」。未知设施保留原名，缺序号时只展示名称。
- [x] `infrast_recycle_product`：标题下按 `drops` 原顺序逐行显示名称和数量。缺名称时回退到 `itemId`，缺数量时只显示名称。
- [x] `product_incorrect`、`product_unknown`、`product_changed`、`product_change_fail`：有设施或产物时显示本地化名称，区分当前产物与切换后的产物。兼容 Core 的 `OriginStone` / `OriginiumShard` 等不同标识。`infrast_confirm_button` 表示已确认干员安排。
- [x] `infrast_training_idle`、`infrast_training_completed`、`infrast_training_time_left`：区分训练室空闲、训练完成与训练中，按回调展示干员、技能、专精等级和剩余时间。`infrast_rooms_not_configured` 提示从该房间起未配置排班，保持原样。
- [x] `credit_full_only_buy_discount`：说明仅购买折扣商品后信用点超限，有 `credit` 时显示余额。
- [x] `credit_fight_completed`、`visit_completed`、`dorm_double_confirmed`、`clue_exchange_unlocked`：复用 WPF 任务名、调动确认和线索交流文案。这些 ProcessTask 节点没有干员或线索明细。
- [x] `unknown_task`：列出 `tasks` 中的未定义任务名并展示 `why`，缺原因时提示资源可能损坏或版本不匹配。隐藏内部字段，不推断整个队列已停止。

Award 目前通过任务链分节与汇总展示领取奖励的执行结果。月度兑换节点的归一化与执行记录见 [027](027-schedule-kernel.md)。本节沿用现有 WS 契约。

**TaskChain / 错误通用**

- [x] `task_chain_*` 分节与 `completed` 汇总卡沿用原结构，按任务类型描述符本地化链名，未知链保留原名。耗时和错误码用徽标展示，`OutOfMemory` / `GpuDeviceRemoved` 附简短说明。`extra` 保留 `what` / `why` 原文，隐藏参数摘要。`finished_tasks` 可能含失败项，显示为「已执行任务」；按 `chains[].status` 提示本轮是否有任务出错。
- [x] `subtask_error` 通用兜底：按实际提供的 `subtask`、`what`、`why` 组合错误文案，省略重复信息；缺少上下文时仍显示「子任务出错」。
  > 保留 native SwitchTheme 实测后的过滤规则：`ProcessTask` 非 `UnknownTask` 的探测/翻页未命中过滤，`Mall` 的 `VisitBegin` 例外发 `mall_visit_ignored` 警告。`SwitchTheme` 精选结果沿用 WPF `TaskQueue.SwitchTheme.*` 文案与插值。
- [x] 错误类 `why` 映射表：Fight / StartUp / Recruit、基建产物、`unknown_task` 与通用 `subtask_error` 共用 `front/src/lib/tasks/subtask-log.ts` 的 WPF `GetLocalizedWhy` 映射，未收录值原样返回。

### P2 · 交互增强（可选，不阻塞）

#### P2.1 / P2.2 · 掉落与公招详情

共用 `log-detail-popover.svelte`。卡面悬停 300 ms 打开，鼠标可移入浮层滚动；点击固定，触屏轻触或键盘 Enter / Space 打开，Esc、关闭按钮或点外部关闭。模块级单一活动标识保证日志区同一时间只开一个详情：固定 A 后再悬停或打开 B 即关闭 A。浮层通过 Portal 渲染，随虚拟列表行卸载（滚出可视区也主动关闭）；宽屏优先从左侧弹出以免遮挡相邻日志行，窄屏回退底部并碰撞翻转。资源按打开的详情加载，使用 [014](archive/014-resource-data-api.md) 的现有目录与鉴权图片接口，目录或图片不可用时仍可读文字。WS 契约不变。

- [x] **P2.1 `stage_drops`**：卡面与详情共用 `stats` 排序；详情最多五列，展示图标、名称、累计量与正新增量（目录缺项显示占位图标与原文）。`furni` 借用 `3401` 图标，名称保留「家具」。空掉落不提供详情。仅加载材料目录（`items.loadCatalog()`），不触发仓库查询、不清除识别进度。
- [x] **P2.2 `recruit_result`**：卡面保留首组标签和 5 星及以上高亮。详情按 Core 顺序展示 `result[]` 的星级、标签和候选数，首组默认展开，组内按 `opers[].level` 星级降序（同星级保持 Core 顺序），展开后才挂载头像。`result` 缺失、为空或行无有效标签/干员时回退扁平 `tags`/`opers`；分组缺候选时显示明确占位文案而非空白内容，单组无候选（卡面已完整展示标签）不开放浮层；兼容 Stub 扁平 `tags/opers` 与字符串干员项；不推断潜能、是否新干员或最终选择。

#### P2.3 · 作战上下文增强（待实施）

参考 `MaaWpfGui/Main/AsstProxy.cs` 的 `StartButton2` / `AnnihilationConfirm`、`FightTaskUserControlModel.Callback.cs` 的 `UseMedicine` / `FightTimes`，以及 MaaCore 的 `MedicineCounterTaskPlugin` 和 `FightTimesTaskPlugin`。以下为候选字段，实施每项前先更新 [001 的 WS 事件契约](001-architecture.md)，再改归一化、测试、前端映射与双语文案。

1. [ ] **药剂使用日志**。将 `SubTaskExtraInfo/UseMedicine` 从 `core_event` 提升为 `medicine_used`（info），保留 `count`、`is_expiring` 和可选 `medicines[].{use,inventory,expire_days}`。分别展示本次普通药或临期药用量，有明细再列使用量和库存。缺字段不补零、不从库存反推用量。与 [019 日报](019-daily-report.md) 共用事件，日报持久化另行实现。
2. [ ] **次数未用完告警**。按 `task_id` 记录下发给 Core 的 Fight `times` 上限；覆盖热更新成功、拒绝、回滚与回滚失败（不确定时丢弃上限）。仅在 `fight_times.finished=true`、有效正整数 `series` 且 `times_finished < times_limit < times_finished + series` 时，补 `params.times_limit` 并升为 warning，按 `Asst.Fight.TimesUnused` 显示已完成、下一轮倍率、预计合计与上限。例如 6 次已完成、下一轮 6 连战、上限 10 次，提示将超过上限而停止。正常达限、无限制或上限未知仍用 P1 结束文案。避免读取前端草稿或 `ProcessTask.max_times`。
3. [ ] **开始行动摘要**。在 daemon 的事件消费线程按运行批次和 `task_id` 维护 Fight 上下文。配对本轮 `sanity_before_stage`、未结束的 `fight_times`，将可靠的次数区间、理智消耗、当前/上限理智与本任务累计普通药、临期药、源石次数作为 `mission_started.params` 的可选字段。次数区间为 `times_finished+1` 到 `times_finished+series`，`sanity_cost` 已含倍率。源石使用计数与 `stone_used.exec_times` 核对，避免重复累加。保留 `exec_times` 轮次兜底和各独立事件，前端只格式化当前事件。

**状态与验收**：MaaCore 回调仍仅投递原始消息。每轮上下文消费后失效，识别失败、`finished`、缺失或乱序不得复用上轮数据；链结束、出错、停止及新批次启动清理任务状态。覆盖多条 Fight、参数热更新与失败补偿、Stub 先报开始行动、Native 先报理智、WS 中途加入与丢帧。补 `test_event_normalizer.cpp` 和涉及的运行跟踪/队列测试；用 Stub 与 Native 事件回放核对中英文摘要及降级文案。

## 实现约束与改动面

- 前端：新增/整理按 `kind` 的格式化注册表（`front/src/lib/tasks/` 或 `log-card.svelte` 邻近模块），泛化条目默认不再输出裸参数摘要；`log-card.svelte` 仅保留少量富渲染特化（`stage_drops` / `recruit_result`）与格式化回退。
- i18n：双 locale 增键，优先复用 WPF 已有键名语义；数值/列表插值走 `t`/`tm`，运行期切语言随动。
- 后端：原则上零改动；若补字段则改 `webui/src/bus/event_normalizer.cpp` 与 `webui/tests/test_event_normalizer.cpp`，并同步 `001-architecture.md` 的 WS 契约说明。
- 决策记录：落地时同步 [001 架构说明](001-architecture.md)的日志渲染契约（按 kind 格式化，少量事件使用专用卡片），并更新[任务队列对齐计划](011-taskqueue-parity.md) P0.1 的「WPF 对照补充」条目。

## 验收

- Stub 六链回放与 native 真实跑六链日志中，常见事件不出现 `task:`、`exec_times:`、`taskchain:` 等内部键值作为主要展示；设施名、标签列表、产物列表、掉落与公招结果可读。
- 中英文 locale 均无硬编码文案；未知 kind / `core_event` 仍显示 `what`/`why` 原文。
- 虚拟滚动、1000 条环形缓冲、自动跟随/上滑暂停行为不回归；`pnpm check`、`pnpm build`、`ctest` 通过。
