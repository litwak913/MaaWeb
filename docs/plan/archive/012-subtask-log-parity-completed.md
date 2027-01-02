# 012 · 核心六链日志与掉落、公招详情

> 归档自[现行计划](../012-subtask-log-parity.md)。当前接口与配置以[架构说明](../001-architecture.md)为准。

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

Award 目前通过任务链分节与汇总展示领取奖励的执行结果。月度兑换节点的归一化与执行记录见 [027](../027-schedule-kernel.md)。本节沿用现有 WS 契约。

**TaskChain / 错误通用**

- [x] `task_chain_*` 分节与 `completed` 汇总卡沿用原结构，按任务类型描述符本地化链名，未知链保留原名。耗时和错误码用徽标展示，`OutOfMemory` / `GpuDeviceRemoved` 附简短说明。`extra` 保留 `what` / `why` 原文，隐藏参数摘要。`finished_tasks` 可能含失败项，显示为「已执行任务」；按 `chains[].status` 提示本轮是否有任务出错。
- [x] `subtask_error` 通用兜底：按实际提供的 `subtask`、`what`、`why` 组合错误文案，省略重复信息；缺少上下文时仍显示「子任务出错」。
  > 保留 native SwitchTheme 实测后的过滤规则：`ProcessTask` 非 `UnknownTask` 的探测/翻页未命中过滤，`Mall` 的 `VisitBegin` 例外发 `mall_visit_ignored` 警告。`SwitchTheme` 精选结果沿用 WPF `TaskQueue.SwitchTheme.*` 文案与插值。
- [x] 错误类 `why` 映射表：Fight / StartUp / Recruit、基建产物、`unknown_task` 与通用 `subtask_error` 共用 `front/src/lib/tasks/subtask-log.ts` 的 WPF `GetLocalizedWhy` 映射，未收录值原样返回。

### P2 · 交互增强（可选，不阻塞）

#### P2.1 / P2.2 · 掉落与公招详情

共用 `log-detail-popover.svelte`。卡面悬停 300 ms 打开，鼠标可移入浮层滚动；点击固定，触屏轻触或键盘 Enter / Space 打开，Esc、关闭按钮或点外部关闭。模块级单一活动标识保证日志区同一时间只开一个详情：固定 A 后再悬停或打开 B 即关闭 A。浮层通过 Portal 渲染，随虚拟列表行卸载（滚出可视区也主动关闭）；宽屏优先从左侧弹出以免遮挡相邻日志行，窄屏回退底部并碰撞翻转。资源按打开的详情加载，使用 [014](014-resource-data-api.md) 的现有目录与鉴权图片接口，目录或图片不可用时仍可读文字。WS 契约不变。

- [x] **P2.1 `stage_drops`**：卡面与详情共用 `stats` 排序；详情最多五列，展示图标、名称、累计量与正新增量（目录缺项显示占位图标与原文）。`furni` 借用 `3401` 图标，名称保留「家具」。空掉落不提供详情。仅加载材料目录（`items.loadCatalog()`），不触发仓库查询、不清除识别进度。
- [x] **P2.2 `recruit_result`**：卡面保留首组标签和 5 星及以上高亮。详情按 Core 顺序展示 `result[]` 的星级、标签和候选数，首组默认展开，组内按 `opers[].level` 星级降序（同星级保持 Core 顺序），展开后才挂载头像。`result` 缺失、为空或行无有效标签/干员时回退扁平 `tags`/`opers`；分组缺候选时显示明确占位文案而非空白内容，单组无候选（卡面已完整展示标签）不开放浮层；兼容 Stub 扁平 `tags/opers` 与字符串干员项；不推断潜能、是否新干员或最终选择。
