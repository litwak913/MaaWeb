# 012 · 一键长草日志展示与 WPF 的核心可读性对齐

> 基准：`MaaWpfGui/Views/UI/TaskQueueView.xaml`、`Main/AsstProxy.cs`（`ProcSubTask*`）、`ViewModels/UserControl/TaskQueue/*.Callback.cs`、`Constants/UILogColor.cs`；现状：`webui/src/bus/event_normalizer.cpp`、`front/src/lib/api/run-log.svelte.ts`、`front/src/lib/components/tasks/log-card.svelte`、`front/src/lib/components/tasks/run-summary.svelte`。
> 关联：[M3 前端日志决策](005-m3-frontend.md)、[WS 事件契约](001-architecture.md)、[任务队列对齐计划](011-taskqueue-parity.md) P0.1。
> 本文只覆盖「一键长草」页 `sub_task` 日志的**可读性对齐**，不是 WPF 展示形态的逐项移植。

## 结论与边界

目标：核心六链（`StartUp → Fight → Award → Mall → Infrast → Recruit`）的日志读起来接近 WPF 的人类可读文案，常见事件不再以原始参数键值作为主要信息；保留 front 现有虚拟列表、统一四档 level、单一渲染体系。

非目标（明确不对齐，避免重复立项）：

- **卡片分组**（`LogCardItemViewModel`、起止时间、`LogCardSplitMode`）与**游戏截图缩略图**
- **纯文本 / 卡片两种日志样式切换**（`UseCardLog`）
- **WPF 细粒度颜色体系、Bold、Toast / 成就 / 通知联动**
- **移除虚拟滚动或 1000 条环形缓冲**（Web 端保留）
- **Tooltip**（掉落材料、公招详情）暂缓，非阻塞阅读
- **WPF 所有分支逐条移植**：肉鸽、Copilot、活动、弹窗、资源损坏流程等仍按 [003](003-backlog.md) / 各自计划，不进入本页日志流
- **运行期上下文强绑定摘要**：如 WPF 用 `FightReport`/`SanityReport` 拼「开始行动 x 次 -n 理智 + 当前理智 + 药/石计数」；若 front 低成本可取则做，需大改后端状态才拿到的信息可降级为简洁文案，不硬追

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

- [ ] `enter_facility`：本地化设施名 + 两位序号（对齐 WPF「当前设施: 贸易站 03」），隐藏原始 `facility/index`
- [ ] `infrast_recycle_product`：标题 + 产物逐行列表（对齐 WPF 回收站产出），不显示原始 `drops` JSON/数组摘要
- [ ] `product_incorrect`、`product_unknown`、`product_changed`、`product_change_fail`、`infrast_confirm_button`：核对语义与必要参数（设施/产物名若存在则本地化展示）
- [ ] `infrast_training_idle`、`infrast_training_completed`、`infrast_training_time_left`、`infrast_rooms_not_configured`：消费技能/时间等参数生成完整句
- [ ] `credit_full_only_buy_discount`：带信用点数值的可读文案（对齐 WPF 显示 `credit`）
- [ ] `credit_fight_completed`、`visit_completed`、`dorm_double_confirmed`、`clue_exchange_unlocked`：核对完整句，必要时接入干员/线索等参数
- [ ] `unknown_task` 等错误类：展示关键原因，隐藏 `taskchain/taskid/subtask` 内部字段（`start_game_failed` / `stop_game_failed` 已在 Fight / StartUp 完成）

**TaskChain / 错误通用**

- [ ] `task_chain_*` 与 `completed` 汇总卡保留现有结构；仅统一文案语气与参数展示（耗时、错误码保持徽标）
- [ ] `subtask_error` 通用兜底：展示 `subtask`、`what`、`why` 的可读信息；已知 `why` 走本地化映射，未知原样兜底
  > 2026-12-29 部分落地（native SwitchTheme 实测驱动）：`ProcessTask` 非 `UnknownTask` 的 `SubTaskError` 不再落入红色 `subtask_error`（对齐 WPF 过滤 core 探测/翻页未命中；`Mall` `VisitBegin` 例外发 `mall_visit_ignored` warning），非 `ProcessTask` 仍走 `subtask_error` 兜底；同时补 `SwitchTheme` 精选结果日志 `switch_theme_succeeded` / `switch_theme_already_set` / `switch_theme_locked` / `switch_theme_skipped` / `switch_theme_not_found`（复用 WPF `TaskQueue.SwitchTheme.*` 文案与插值，不裸显 `theme:` 键值摘要）。其余非 ProcessTask `why` 本地化映射仍待做。
- [ ] 错误类 `why` 映射表：`front/src/lib/tasks/subtask-log.ts` 已覆盖 WPF `GetLocalizedWhy`，未收录值原样返回。Fight / StartUp / Recruit 已接入，待通用 `subtask_error` 复用。

### P2 · 交互增强（可选，不阻塞）

- [ ] `stage_drops` 材料悬停详情（对齐 WPF Tooltip 信息）
- [ ] `recruit_result` 悬停展示 tags/干员详情
- [ ] 需要后端补字段才能实现的 WPF 上下文摘要（开始行动次数/理智/药剂汇总、次数未用完提示等），按收益单独评估并先更新 [WS 事件契约](001-architecture.md)。

## 实现约束与改动面

- 前端：新增/整理按 `kind` 的格式化注册表（`front/src/lib/tasks/` 或 `log-card.svelte` 邻近模块），泛化条目默认不再输出裸参数摘要；`log-card.svelte` 仅保留少量富渲染特化（`stage_drops` / `recruit_result`）与格式化回退。
- i18n：双 locale 增键，优先复用 WPF 已有键名语义；数值/列表插值走 `t`/`tm`，运行期切语言随动。
- 后端：原则上零改动；若补字段则改 `webui/src/bus/event_normalizer.cpp` 与 `webui/tests/test_event_normalizer.cpp`，并同步 `001-architecture.md` 的 WS 契约说明。
- 决策记录：落地时更新 [M3 前端决策](005-m3-frontend.md)的日志渲染规则（按 kind 格式化，少量事件使用专用卡片），同步[任务队列对齐计划](011-taskqueue-parity.md) P0.1 的「WPF 对照补充」条目。

## 验收

- Stub 六链回放与 native 真实跑六链日志中，常见事件不出现 `task:`、`exec_times:`、`taskchain:` 等内部键值作为主要展示；设施名、标签列表、产物列表、掉落与公招结果可读。
- 中英文 locale 均无硬编码文案；未知 kind / `core_event` 仍显示 `what`/`why` 原文。
- 虚拟滚动、1000 条环形缓冲、自动跟随/上滑暂停行为不回归；`pnpm check`、`pnpm build`、`ctest` 通过。
