# 012 · 一键长草日志展示与 WPF 的核心可读性对齐

> 基准：`MaaWpfGui/Views/UI/TaskQueueView.xaml`、`Main/AsstProxy.cs`（`ProcSubTask*`）、`ViewModels/UserControl/TaskQueue/*.Callback.cs`、`Constants/UILogColor.cs`；现状：`webui/src/bus/event_normalizer.cpp`、`front/src/lib/api/run-log.svelte.ts`、`front/src/lib/components/tasks/log-card.svelte`、`front/src/lib/components/tasks/run-summary.svelte`。
> 关联：[M3 前端日志决策](archive/005-m3-frontend.md)、[WS 事件契约](001-architecture.md)、[任务队列 P0.1](archive/011-taskqueue-parity-completed.md#p01-日志流已落地)。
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

[P1 核心六链文案、P2.1 掉落详情和 P2.2 公招详情](archive/012-subtask-log-parity-completed.md)已实现。好友访问与基地产物日志的真机复核仍由 [002](002-mvp.md#native-真机待验不阻塞-m3) 跟踪。

### P2 · 交互增强（可选，不阻塞）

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
- 决策记录：落地时同步 [001 架构说明](001-architecture.md)的日志渲染契约（按 kind 格式化，少量事件使用专用卡片），并更新[任务队列对齐计划](011-taskqueue-parity.md)的日志进度。

## 验收

- Stub 六链回放与 native 真实跑六链日志中，常见事件不出现 `task:`、`exec_times:`、`taskchain:` 等内部键值作为主要展示；设施名、标签列表、产物列表、掉落与公招结果可读。
- 中英文 locale 均无硬编码文案；未知 kind / `core_event` 仍显示 `what`/`why` 原文。
- 虚拟滚动、1000 条环形缓冲、自动跟随/上滑暂停行为不回归；`pnpm check`、`pnpm build`、`ctest` 通过。
