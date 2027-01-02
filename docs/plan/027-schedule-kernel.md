# 027 · 统一日程内核（薄内核 + 门控 / 记录 / 预览）

> 状态：**M5.0–M5.2 已完成**。[里程碑](002-mvp.md)记录分期验收结果和剩余 Native 真机验证。
> 基准：上游 `MaaAssistantArknights@11b8e773f0`（`src/MaaWpfGui`）；MaaWeb 现状 `webui/src/{tasks,resources,bus,config,http,app}`、`front/src/lib/{tasks,api,components/tasks}`。
> 关联：[000 决策](000-overview.md)、[001 架构](001-architecture.md)、[002 里程碑](002-mvp.md)、[011 长草页对齐](011-taskqueue-parity.md)（P2.5 执行记录 / P3.2 定时任务）、[023 资源接口（二）](023-resource-data-api-parity.md)、[026 已关闭问题](archive/026-task-form-gap-audit-closed.md)（P1.1 / P1.2 / P1.6）、[018 全局设置](018-global-settings-parity.md)、[019 作战日报](019-daily-report.md)。
> 本文**推翻** [023](023-resource-data-api-parity.md) 的「daemon 不实现 `-1` 时间轮换、由前端按 `period` 选择」，变更已写入 [000](000-overview.md) 决策表与 [001](001-architecture.md) 契约。

## 0. 决策摘要（见 000 决策表）

| # | 决策 | 结论 | 关键理由 |
| --- | --- | --- | --- |
| D27 | 统一日程内核范围 | 只做**薄内核**：游戏历与墙钟、per-entry 决策协议（整条跳过 / 变体选择 / 参数门控）、执行记录、只读预览。**不含定时触发器**（留 [011 P3.2](011-taskqueue-parity.md)） | 触发器需长驻线程、错过补偿、运行态互斥与强制启动；门控是启动时一次纯函数。硬合成一个调度器会让纯函数部分被线程与锁污染 |
| D27a | 时间基准 | 游戏历（客户端固定时区偏移 + 每日 04:00 换日）用于周排班 / 每日 / 每月 / 关卡开放；**daemon 本机墙钟仅用于 Infrast 自定义方案时段**；活动窗口是数据（epoch ms），不是时钟 | 对齐上游：周排班走 `ToYjDateTime()`，方案时段走 `DateTime.Now.ToLocalTime()`。同一任务内两套时间基是**有意为之**，须在 001 写明 |
| D27b | 执行记录 | 存**游戏历键**（`yj_day` / `yj_month` / `iso_week`）+ `client_type` + `at_ms`；**daemon 独占写**，`PUT /api/tasks` / `PUT /api/config` 中的 `records` 一律被 daemon 现有值覆盖；复制任务 / 导入配置清空 | 避免整份 PUT 覆盖刚写回的记录；避免切客户端后误跳过。上游 Mall 无 `ClearTaskData`（复制继承「今天已完成」），此处为**有意差异** |
| D27c | Infrast 方案时段跨午夜 | **不支持**，`start > end` 在导入与写入校验时报错 | 与上游 `p[0] <= now <= p[1]` 一致；避免静默错配 |
| D27d | 配置 `version` | **不 bump**：全部为可选字段，且 `gui` 未知键透传、旧 daemon 会忽略 | 保持向前兼容；001 需明确记录该判断 |
| D27e | 预览与启动一致性 | 预览与启动**共用同一 evaluate 函数**；全部跳过仍返回 `409 no_runnable_tasks` | 避免「预览能跑、启动跳过」；不改变现有启动语义 |
| D27f | 不照搬上游惰性星期 | 每次评估实时计算游戏历，不缓存 `CurDayOfWeek` | 上游 `CurDayOfWeek` 只在鹰历 00:00/12:00 整点或跨日刷新，04:00 刚过的启动可能用前一天星期 |

## 1. 目标与非目标

**目标**

1. 抽出独立叶子模块提供统一时间基准，供 StageCatalog、Fight、记录判定、[019 日报](019-daily-report.md) 共用。
2. 把 Fight 的启动预检泛化为逐条决策协议，覆盖**整条跳过 / 变体选择 / 参数门控**三类。
3. 统一执行记录：形态、due 判定、事件写回、清除语义、客户端隔离、并发策略。
4. 提供只读预览 API，使前端不再用浏览器时钟，并让「配了但没生效」变得可解释。

**非目标（本轮）**

- 定时触发器、强制启动、唤醒、提前通知（[011 P3.2](011-taskqueue-parity.md)、[018](018-global-settings-parity.md)）。
- `UserDataUpdate` / `DepotMaintain`（类型未注册，见 [026 P1.7](026-task-form-gap-audit.md)）。
- 运行时长限制（[018 G2](018-global-settings-parity.md)）。
- Infrast 完成后自动轮换（事件游标，非时间规则）。
- 活动窗口数据源改动（`StageActivitySource` 保持现状）。
- Mall 客户端默认黑名单、Award 危险选项二次确认等表单缺口（[026 P2.4 / P2.5](026-task-form-gap-audit.md)）。

## 2. 现状盘点

### 2.1 上游机制（`src/MaaWpfGui`，@ `11b8e773f0`）

| 机制 | 作用层级 | 时间基准 | 上游位置 | MaaWeb 现状 |
| --- | --- | --- | --- | --- |
| 定时启动队列（8 槽、`IsEnabled` 三态、仅一次、强制启动、提前通知、唤醒） | 触发启动 | 本机墙钟，分钟 `==` + 30s tick | `Configuration/Global/Timer.cs`、`TimerSettings.cs`、`ViewModels/UI/TaskQueueViewModel.cs:890-939,1089-1260` | 未做 |
| Infrast 每周排班 | 整条跳过 | 游戏历星期 | `InfrastTaskUserControlModel.cs:736-740` | [已实现](../../webui/src/tasks/infrast.cpp) |
| Fight 每周排班 | 整条跳过 | 游戏历星期 | `FightTaskUserControlModel.cs:1776-1780` | [已实现](../../webui/src/tasks/fight.cpp) |
| Infrast 方案时段轮换（`PlanSelect == -1`） | 变体选择 | **本机墙钟** | `InfrastTaskUserControlModel.cs:765-789` | [daemon 按本机墙钟解析](../../webui/src/tasks/infrast.cpp) |
| Infrast 完成后自动轮换 | 事件游标 | 非时间 | `InfrastTaskUserControlModel.cs:645-665`、`Main/AsstProxy.cs:1598-1605` | 未做 |
| Mall 访好友 / 信用作战一天一次 | **参数门控** + 记录 | 游戏历 date vs `*LastTime` | `MallTask.cs:97-134`、`MallTaskUserControlModel.cs:201-264`、`AsstProxy.cs:2356-2385` | [每日门控](../../webui/src/tasks/record_gates.cpp)与完成事件写回已接入 |
| Award 凭证商店月度兑换 | **参数门控**（6 个 core 键）+ 记录 | 游戏历 year+month | `AwardTask.cs:120-134`、`AwardTaskUserControlModel.cs:239-340` | [月度门控](../../webui/src/tasks/record_gates.cpp)与分商店写回已接入 |
| UserDataUpdate 触发间隔 | 整条跳过 + 子项分别 due | 游戏历 date / `ISOWeek` | `UserDataUpdateTaskUserControlModel.cs:83-183` | 类型未注册；记录可复用识别快照 `synced_at` |
| Fight 选关（`open_days` + 活动窗口 + 资源收集） | 变体选择 | 游戏历星期 + 活动窗口 | `Models/StageInfo.cs:178-204`、`Services/StageManager.cs:907` | 已实现（`webui/src/resources/stage_catalog.cpp`） |
| 临期药 / 活动 48h | 参数派生 | 活动窗口 + 游戏历星期 | `FightTaskUserControlModel.cs:1442-1454` | 已实现；`8 - iso_day` 与上游 `((7 - dow + 7) % 7) + 1` **等价**（已核对） |
| DepotMaintain 活动期 / 资源全开放跳过 | 整条 + 逐 plan 跳过 | 活动窗口 + 游戏历星期 | `DepotMaintainTaskUserControlModel.cs:870-889,960-973` | 未做 |
| 运行时长限制 | 停止触发 | `DateTime.UtcNow` + 分钟 | `TaskQueueViewModel.cs:941-1010`、`States/RunningState.cs:166-204` | 未做 |
| 一次性覆盖复位（Recruit 加急、Fight 碎石/药剂/次数/指定掉落） | 运行前复位 | 事件 / 强制定时启动前 | `TaskQueueViewModel.cs:2317-2341`、`AsstProxy.cs:1689` | Recruit 加急已一次性化（[026 P1.3](026-task-form-gap-audit.md) 关闭，定时强制启动复位随触发器后置）；Fight 一次性覆盖复位待统一 |
| 作战日报 / 成就 / 更新检查 | 存储分片 / 统计 / 触发 | 游戏历 | `Helper/DailyReportStore.cs:250`、`AchievementTrackerHelper.cs:551`、`TaskQueueViewModel.cs:1515-1521` | 日报未做（[019](019-daily-report.md)） |

**共享抽象**：上游唯一的游戏时间助手是 `Extensions/DateTimeExtension.cs:26-53`（`ToYjDateTime` = 客户端时区偏移 − 4h），采用率部分；定时器与 Infrast 时段用本机墙钟，活动窗口用 `DateTime.UtcNow`。

### 2.2 MaaWeb 现状

| 能力 | 位置 | 性质 |
| --- | --- | --- |
| 游戏历与本机墙钟 | [schedule/game_calendar.h](../../webui/include/schedule/game_calendar.h)、[实现](../../webui/src/schedule/game_calendar.cpp) | 传入 Unix 毫秒，游戏历另指定客户端 |
| 活动窗口状态 / stale | `webui/src/resources/activity_source.cpp:177-186,351-360` | 纯函数 + 缓存新鲜度 |
| 选区评估 | [tasks/entry_decision](../../webui/src/tasks/entry_decision.cpp)、[Fight 策略](../../webui/src/tasks/fight.cpp) | Fight 与 Infrast 共用[周排班判断](../../webui/include/schedule/rule.h)，Mall 与 Award 共用[执行记录](../../webui/include/schedule/records.h) |
| 追加与热更新 | [task_executor](../../webui/src/tasks/task_executor.cpp)、[queue_control](../../webui/src/tasks/queue_control.cpp) | 共享本轮决策，跳过项不进入运行映射 |
| Infrast `gui` | [normalize_infrast_gui](../../webui/src/tasks/infrast.cpp) | 已校验开关、周排班和房间表，启用顺序与 `facility` 失配时清除旧表 |
| 配置写回 | [ConfigStore](../../webui/src/config/config_store.cpp) | `apply_task_records` 部分更新，整队与整份配置保存保留最新记录 |
| 事件写回 | [RecordWriter](../../webui/src/tasks/record_writer.cpp) | drain 只入槽，独立 `jthread` 取走批次并写盘 |
| 基建方案预览 | [schedule.svelte.ts](../../front/src/lib/api/schedule.svelte.ts)、[方案字段](../../front/src/lib/components/tasks/infrast-plan-field.svelte) | 每分钟读取一次 daemon 对已保存条目的决策 |

M5.0–M5.2 的契约与并发边界见 [001](001-architecture.md#日程内核决策协议与执行记录027)。

### 2.3 上游陷阱（明确不照搬）

1. `CurDayOfWeek` 惰性刷新（`TaskQueueViewModel.cs:1494-1513`）→ 每次实时计算。
2. Mall `*LastTime` 存 `"yyyy/MM/dd HH:mm:ss"` 字符串、解析失败 fail-open（`MallTask.cs:50,70,108-113`）→ 存游戏历键；记录**缺失或非法视为未完成**（保留 fail-open）。
3. Mall 无 `ClearTaskData` → 复制任务/配置继承「今天已完成」→ 我们复制即清空。
4. `AwardTask.IsExchangedThisMonth` 是 year+month 相等而非「每月 1 日重置」（`AwardTask.cs:120-124`）→ 采用 `yj_month` 键，语义一致。
5. 定时器分钟 `==` + 单调守卫（`TaskQueueViewModel.cs:913-918,1117,1125`）→ 无错过补偿、时钟回拨吞 tick；本轮不做触发器，但内核不得预设「精确分钟等值」。
6. 强制定时启动只重置「右键半选」标志，**不清任何已完成记录**（`TaskQueueViewModel.cs:1254`）→ 未来触发器不得清记录。
7. `CheckTimers` 硬编码 8 槽而通知遍历 `TimerList.Count`（`:1095` vs `:1149`）→ 触发器落地时统一槽位语义。
8. 活动窗口两套时区换算并存（`Models/MaaApi/SideStoryActivity.cs:65,69` 转本地 vs `Services/StageManager.cs:497` 减 TimeZone 转 UTC）→ MaaWeb 已统一为 epoch ms，保持。

## 3. 架构

### 3.1 模块划分

新增叶子模块 `schedule/`（只依赖 `util` 与 nlohmann；不碰 core、不落盘、不起线程）：

```
webui/include/schedule/ + webui/src/schedule/
├── game_calendar   纯函数：client_utc_offset_hours、yj_day_index/of_week、
│                   yj_date_key / yj_week_key / yj_month_key、next_yj_day_ms / next_yj_month_ms、
│                   墙钟 local_date / local_minute / tz_offset_minutes / next_local_minute_ms
├── rule            weekly_gate(days, calendar)
├── records         make_record、record_due、部分更新、合并、清除和客户端隔离
└── preview         聚合为 API 负载（注入 catalog / depot / plan 快照）
```

`tasks/` 侧（依赖 `schedule`）：

```
├── entry_decision  EntryDecision 协议 + evaluate_selection()（按 type 分派）
├── fight.cpp       迁入决策协议（行为与 kind 不变）
├── infrast.cpp     新增周排班 gate + 方案时段 pick + normalize_infrast_gui
├── record_gates    Mall 每日与 Award 月度参数门控
└── record_writer   bus 监听者（drain 只入槽）+ 独立 jthread 写盘
```

关卡目录与任务注册表共用 `schedule::server_for_client_type`，区服和固定时区偏移取自同一份映射。`resources/stage_catalog.h` 保留 `resources::client_utc_offset_hours` 与 `resources::yj_day_*` 兼容别名。关卡目录、活动缓存和事件时间戳共用 [`util::system_now_ms`](../../webui/include/util/clock.h)。

### 3.2 时间基准

| 用途 | 基准 | 实现 |
| --- | --- | --- |
| 周排班、每日 / 每月 / 每周记录、关卡 `open_days` | 游戏历 | `client_utc_offset_hours`（Official/Bilibili/txwy=+8、YoStarJP/KR=+9、YoStarEN=−7、未知回落 +8）+ 04:00 换日 |
| Infrast 方案时段 | **daemon 本机墙钟** | 本机 `local_minute`（含 DST），闭区间 `start <= now <= end` |
| 活动窗口 / 资源收集 | 数据 | `StageActivitySource` 解析出的 epoch ms |
| 预览 `next_due_at` | 游戏历换日或换月时刻 | `next_yj_day_ms` / `next_yj_month_ms`（按客户端偏移换算） |

`next_due_at` 表示下一个命中的游戏日 04:00，Mall 每日与 Award 月度记录分别使用下一游戏日和下一游戏月首日。`next_change_at` 表示严格晚于当前时刻的下一时段起点（Unix 毫秒）。按实际时间线查找，夏令时跳过的分钟不会命中，重复的分钟可以再次命中。没有时段时返回 `null`。

### 3.3 决策协议

[`EntryDecision`](../../webui/include/tasks/entry_decision.h) 已接入启动预检。`skip` 为空表示执行，非空时作为跳过日志的 kind，`level` 默认为 `info`。`overrides` 是下发给 core 前要覆盖的参数，`locked` 保存本轮复核所需的输入和派生值。`next_due_at` 与 `next_change_at` 分别为下一次可执行和变体切换的 Unix 毫秒时间戳，未知时留空。`note` 用于说明命中的变体。

- [`prepare_decisions`](../../webui/src/http/http_api_control.cpp) 按选区需求在锁外读取关卡、仓库和基建方案快照。`StartSelection::decisions` 以原下标为键保存所有选中条目的决策，[基建方案预检](../../webui/src/tasks/infrast.cpp)仅在 `evaluate_selection` 判断周排班命中后才加载自定义方案。回锁复核队列、客户端及连接配置后才使用决策。跳过原因和回落告警通过 `publish_skip` 发布，只有跳过项进入 `skipped_indices`。
- [`task_executor`](../../webui/src/tasks/task_executor.cpp) 跳过 `skip` 非空的条目，再应用参数覆盖、展开基建文件并追加任务。直接启动与自动连接使用同一份决策。
- [`queue_control`](../../webui/src/tasks/queue_control.cpp) 从跟踪器同时取得任务 ID 和决策，先调用 `accepts(entry)` 复核，热更新与回滚都调用 `apply(params)`。Fight 冻结活动临期药下限，普通临期药天数仍可修改。

[Mall / Award 门控](../../webui/src/tasks/record_gates.cpp)保留空 `skip`，用 `overrides` 改写下发值。`locked.params` 记录原配置布尔值（缺省为 `null`），供热更新复核。启用任一商店或显式填写底层购买参数时，六个兑换键全部按 GUI 开关、子项和记录派生。未配置商店和购买参数时保持空决策，运行中也不能新增购买参数。

### 3.4 各任务策略

| 任务 | 规则 | 基准 | 产出 |
| --- | --- | --- | --- |
| Fight | 迁入，行为与 kind 不变 | 游戏历 + 活动窗口 + 库存 | 现有 4 种 skip（`fight_skipped_weekly_schedule` / `fight_skipped_no_open_stage` / `fight_inventory_unavailable` / `fight_inventory_enough`）+ `stage` / `drops` / `medicine_expire_days` |
| Infrast 周排班 | `gui.infrast.use_weekly_schedule` + `weekly_schedule`（ISO 1–7 数组） | 游戏历星期 | 整条 skip `infrast_skipped_weekly_schedule`（复用 WPF 键 `Infrast.SkippedWeeklySchedule`） |
| Infrast 方案时段 | 自定义模式开启 `gui.infrast.plan_auto` 后，[解析器](../../webui/include/tasks/infrast.h)提供计划名和归一化的时段。按文件顺序取首个命中的闭区间，无匹配时回落首项并发布 `infrast_plan_fallback`。拒绝跨午夜区间（D27c） | daemon 本机墙钟 | `overrides.plan_index` 优先于旧配置中的整数下标。`note` 给出计划名与命中时段，`next_change_at` 给出下一时段起点 |
| Mall 每日一次 | `gui.mall.credit_fight_once_a_day`（默认 `true`）、`visit_friends_once_a_day`（默认 `false`）+ records | 记录 `yj_day` < 当前游戏日 | `overrides.credit_fight` / `visit_friends` 置 `false` + `locked`；无专门 skip 日志（对齐上游静默降级），但预览 `note` 说明原因 |
| Award 月度兑换 | `gui.award.{green,yellow,red}_ticket_store` + 子项 + records | 记录 `yj_month` < 当前游戏月 | 门控 **6 个 core 键**：`green_ticket_floor1`、`green_ticket_floor2_headhunting_permit`、`green_ticket_floor2_recruitment_permit`（依赖 floor1）、`yellow_ticket_headhunting_permit`、`yellow_ticket_module_data_block`、`red_ticket_module_data_block`。三个 `*_ticket_store` 是 GUI 开关，**不发送 core**（[026 P2.5](026-task-form-gap-audit.md) 修正）。descriptor 新增 6 键并标 `runtime_editable=false`；改子项清空对应记录 |

### 3.5 执行记录

```json
"gui": {
  "mall": {
    "credit_fight_once_a_day": true,
    "records": {
      "credit_fight": { "client_type": "Official", "yj_day": "2027-01-02", "at_ms": 1798853400000 }
    }
  }
}
```

- 键：`yj_day` / `yj_month` / `iso_week`（游戏历）+ `client_type`（隔离）+ `at_ms`（展示/审计）。
- [`record_due`](../../webui/src/schedule/records.cpp) 校验客户端、非负整数时间戳和一个游戏历键。按 `YYYY-MM-DD`、`YYYY-MM` 或 ISO 周年 `YYYY-Www` 比较，早于当前周期才到期。记录缺失、形态非法或客户端不匹配时视为未完成。
- [`ConfigStore::apply_task_records(index, patch, expected)`](../../webui/src/config/config_store.cpp) 按本轮标识追踪移位的原条目。在配置锁内剔除已失效的目标，校验当前客户端和记录形态，按名称合并后原子写入并滚动备份，成功才更新内存。
- **daemon 独占写（D27b）**。整队、整份配置和单项参数保存时，在同一把配置锁内按下标和类型保留最新记录，忽略请求中的记录。绿票或黄票的有效购买子项变化时清空对应商店的记录。仅切换总开关不会清空记录。
- [队列页](../../front/src/lib/api/tasks.svelte.ts)复制时剥离记录。结构编辑在 `PUT /api/tasks` 中带上与新队列等长的 `source_indices`。例如在两条 Mall 之间插入副本，发送 `[0, null, 1]`，两个原条目继续使用自己的记录，副本没有记录。校验和运行中限制见 [001](001-architecture.md#日程内核决策协议与执行记录027)。
- 配置导入使用 [`ConfigUpdate::apply_import`](../../webui/src/tasks/queue_control.cpp) 清空记录。正常启动、备份恢复与普通配置 PUT 保留记录。
- **条目标识**。配置快照和标识在同一把锁内读取。标识仅在进程内有效，普通保存继承，重排按 `source_indices` 转移，复制、新建、导入重新分配。运行中可改下轮购买偏好。绿票、黄票分别维护购买目标版本，子项一旦改变，即使后续改回也会丢弃旧目标的写回。旧事件仍可见于日志。
- **事件写回**。[RecordWriter](../../webui/src/tasks/record_writer.cpp) 在总线启动前注册，不依赖 libcurl。drain 线程经 [TaskRunTracker](../../webui/src/tasks/task_run_tracker.cpp) 一次加锁取得原下标、任务类型、客户端及标识。仅接收本轮非工具任务中匹配当前运行链的 ID。独立线程交换待写批次后释放槽锁，用事件 `ts` 生成记录，同一条目的不同记录合并提交。已接收的完成记录在任务停止后继续写入。
- **连续启动和预览**。共用预检入口在读取配置前调用 `flush()`，按提交和完成序号等待已入槽及在写的请求。失败记日志并唤醒等待者，下一批仍可写入。自动连接复用预检时冻结的决策与标识。
- **停机**。[DaemonApp](../../webui/src/app/daemon_app.cpp) 依次执行 `event_bus->request_stop_and_drain()`、`record_writer.reset()` 和 `task_tracker->reset()`。写回线程处理完已接收的请求再退出。

### 3.6 事件

[归一化器](../../webui/src/bus/event_normalizer.cpp) 仅匹配对应链的 `ProcessTask`、`SubTaskCompleted` 与精确的 `details.task`。整链完成不推断任何子项成功。

| 任务链及节点 | WS `subtask.kind` | 等级 | 写回记录 |
| --- | --- | --- | --- |
| Mall `StageDrops-Stars-3` / `StageDrops-Stars-Adverse` | `credit_fight_completed` | success | `mall.credit_fight` |
| Mall `VisitLimited` / `VisitNextBlack` | `visit_completed` | info | `mall.visit_friends` |
| Award `Monthly{Green,Yellow,Red}TicketCompleted` | `award_monthly_{green,yellow,red}_completed` | success | `award.{green,yellow,red}` |
| Award `Monthly{Green,Yellow,Red}TicketUnderfunded` | `award_monthly_{green,yellow,red}_underfunded` | warning | 无 |
| Award `MonthlyYellowTicketBalanceUnrecognized` | `award_monthly_yellow_balance_unrecognized` | warning | 无 |

Mall 每日限制仅影响下次门控，实际完成即记录。[Stub](../../webui/src/core/core_stub.cpp) 根据 `visit_friends`、`credit_fight` 和六个兑换参数回放，默认成功。测试通过 `StubConfig` 逐店注入告警。Stub 与 Native 共用配置中的记录，冒烟使用独立 `--config`。[日志卡片](../../front/src/lib/tasks/subtask-log.ts)按当前语言显示 WPF `TaskQueue.Award.MonthlyExchange.*` 译文。

### 3.7 预览 API

`GET /api/schedule/preview?mode=all|once|from_here&index=N`（无 body，鉴权同 `/api`）：

```json
{
  "now": 1798853400000,
  "client_type": "Official",
  "yj": { "day": "2027-01-02", "week": "2026-W53", "month": "2027-01", "day_of_week": 6, "next_day_at": 1798920000000 },
  "wall": { "local_date": "2027-01-02", "local_minute": 570, "tz_offset_minutes": 480 },
  "entries": [
    { "index": 0, "type": "Infrast", "run": true, "skip": "", "level": "info",
      "overrides": { "plan_index": 1 }, "note": "方案 B · 08:00–11:59",
      "next_due_at": null, "next_change_at": 1798862400000 }
  ],
  "all_skipped": false
}
```

约束：只读、不写配置、不触发 core；取 catalog / depot / plan 快照时**不得持 `runtime_mutex`**（见 [`prepare_decisions`](../../webui/src/http/http_api_control.cpp)）；core 未就绪时库存类决策降级为 `fight_inventory_unavailable`（`503 core_not_ready` 仅在无法判定时返回）。

启动响应扩展：`202 {started, skipped_indices, decisions:[{index, skip, level}]}`，保留 `skipped_indices` 兼容现有前端（`front/src/lib/api/tasks.svelte.ts:980`）。

### 3.8 配置 schema

无新顶层键；全部落在 `task_queue[].gui.*`（`version` 不 bump，D27d）：

| 段 | 字段 |
| --- | --- |
| `gui.infrast` | `use_weekly_schedule`(bool)、`weekly_schedule`(int[]，1–7)、`plan_auto`(bool)、`rooms`(现有) |
| `gui.mall` | `credit_fight_once_a_day`(bool, 默认 true)、`visit_friends_once_a_day`(bool, 默认 false)、`records.{credit_fight,visit_friends}` |
| `gui.award` | `{green,yellow,red}_ticket_store`（布尔，默认关闭）、`green_ticket_floor1`、`green_ticket_floor2_headhunting_permit`、`green_ticket_floor2_recruitment_permit`、`yellow_ticket_headhunting_permit`、`yellow_ticket_module_data_block`（五个布尔子项默认开启）、`records.{green,yellow,red}` |

[`validate_task_entry`](../../webui/src/tasks/task_queue.cpp) 已接入 [Infrast、Mall 与 Award 偏好校验](001-architecture.md#任务级-gui-状态与自动公招)。`mall_gui_switches` 和 `award_gui_switches` 读取开关时补齐默认值，保存时保留未知字段与缺省状态。红票商店只有模组数据块，`red_ticket_module_data_block` 仅在 core 参数中出现。

## 4. 前端改动

- [任务条目类型](../../front/src/lib/api/types.ts)已声明 Mall 与 Award 偏好。[通用表单](../../front/src/lib/tasks/param-layout.ts)不展示六个底层兑换参数，原始 JSON 仍按描述符校验。商店开关和子项表单见 [026 P2.5](026-task-form-gap-audit.md)。
- [基建表单](../../front/src/lib/components/tasks/infrast-form.svelte)在运行中锁定排班与方案。[运行日志](../../front/src/lib/tasks/subtask-log.ts)按原队列位置显示跳过原因或首项回落告警。
- [自动选择](../../front/src/lib/tasks/infrast-params.ts)只保存布尔开关。原始 JSON 切换文件时清除旧偏好。[保存](../../front/src/lib/api/tasks.svelte.ts)时校验整队，启动已保存的队列时由 daemon 按选区和周排班复核方案。浏览器无需先加载方案目录或预览，也不计算或写回下标。
- [预览客户端](../../front/src/lib/api/schedule.svelte.ts)对已保存的自动排班请求 `mode=once`，按服务器返回的 `now` 在下一分钟刷新。[方案字段](../../front/src/lib/components/tasks/infrast-plan-field.svelte)显示 `wall`、`note` 与距 `next_change_at` 的时间。排班草稿保存后再预览，切换条目或离开页面时取消请求。
- 后续可在队列条目展示跳过原因和下次可执行时间。

## 5. 文档同步清单（先于代码）

[六份计划的文档同步记录](archive/027-schedule-kernel-docs.md)已归档。代码实施与验收见 §7。

## 6. 测试计划（doctest）

| 文件 | 覆盖 |
| --- | --- |
| [test_game_calendar.cpp](../../webui/tests/test_game_calendar.cpp)（已实现） | 客户端区服与时区、04:00 换日、负日序号、闰日、跨年 ISO 周、下一换日时刻、墙钟日期与分钟、冬夏 UTC 偏移 |
| [test_entry_decision.cpp](../../webui/tests/test_entry_decision.cpp) | 已覆盖选区、Fight 四种跳过原因、Infrast 周排班和换日、时段边界、重叠、空档与跨日起点、参数冻结及热更新与回滚 |
| [test_tasks.cpp](../../webui/tests/test_tasks.cpp)、[test_core_adapter.cpp](../../webui/tests/test_core_adapter.cpp) | Mall 与 Award 偏好默认值、类型校验、未知键透传、错误定位与拒绝写盘。Stub 和 Native 在未连接时验证 Award 六个购买参数的追加及改参 |
| [test_start_coordinator.cpp](../../webui/tests/test_start_coordinator.cpp) | 已覆盖 Infrast 三种选区、跳过项缺失文件、预览与启动一致性、锁外读取后复核、三种写入口的自动选班锁定及回滚快照失效 |
| [test_records.cpp](../../webui/tests/test_records.cpp) | 游戏历键、客户端隔离、损坏记录、部分更新、导入清空与参数门控。另见 [PUT 与复制测试](../../webui/tests/test_tasks.cpp)及[预览与启动测试](../../webui/tests/test_start_coordinator.cpp) |
| [test_http_server.cpp](../../webui/tests/test_http_server.cpp) | 预览路由、回环免 token、core 未就绪时的只读访问、`all_skipped` 及配置文件未改写 |
| [test_event_normalizer.cpp](../../webui/tests/test_event_normalizer.cpp) | 四个 Mall 节点和七个 Award 节点，过滤错误链、开始事件及近似名称 |
| [test_record_writer.cpp](../../webui/tests/test_record_writer.cpp) | 工具与迟到事件隔离、停止前已完成子项、慢写跨月、重排、排空及写盘失败恢复。启动协调器另测 Stub 连续运行、警告重试和预览等待 |

必须原样通过：`test_tasks.cpp:594-630,676-797,891-945`、`test_start_coordinator.cpp:760-824`、`test_stage_catalog.cpp:171-185,268-357`、`test_infrast_plans.cpp`（period 校验）、`test_activity_source.cpp:834-861`。[Native 基建测试](../../webui/tests/test_infrast_plans.cpp)还覆盖临时导入方案按时段选班后的追加和改参。

## 7. 分期与验收

| 阶段 | 内容 | 验收 |
| --- | --- | --- |
| **P0** 纯重构 | 抽 `schedule/game_calendar`（`resources` 保留别名）；`EntryDecision` 泛化并迁入 Fight；只读 preview 端点 | 现有 ctest 全绿；preview 与启动决策逐条一致（同一 evaluate）；零配置写入；无行为变化 |
| **P1** 补齐已有字段语义 | Infrast 周排班生效 + 方案时段 daemon 解析 + `normalize_infrast_gui` + 前端去浏览器时钟 | 三模式显隐不变；周排班按游戏历星期跳过并出 `infrast_skipped_weekly_schedule`；period 命中 / 回落对齐上游；浏览器时区 ≠ daemon 时区时结果一致；运行中改 `gui.infrast` 派生值被 `locked` 拒绝；[P1.1、P1.2](archive/026-task-form-gap-audit-closed.md) 均已关闭 |
| **P2** 执行记录（已完成） | Mall 每日 + Award 月度 records + 事件写回 + 复制清空 + 客户端隔离 + Award 归一化 kind + descriptor | 跨游戏日 / 跨游戏月重复启动按记录门控；复制任务与导入配置记录清空；切换客户端不误跳过；运行中 `PUT /api/tasks` 不覆盖并发回写；Award `Underfunded` 不写回；[026 P1.6](archive/026-task-form-gap-audit-closed.md) 已关闭 |

## 8. 风险

1. **并发保存**。三种 PUT 和写回共享配置锁，回归测试在热更新与提交之间插入写回。
2. **Native 回调**。节点名称已对照上游 `ac348a555e` 和发布资源。真实游戏事件仍待验证，缺失完成事件时商店保持可重试。
3. **`skipped_indices` / 409 语义**：Mall / Award 是参数门控，不改变是否跳过；Infrast 周排班新增整条 skip，全部跳过仍 409（保持现状）。
4. **`runtime_mutex` 不得在网络路径持有**：preview 与启动一样要在取 catalog / depot / plan 时解锁。
5. **墙钟 DST**：本机墙钟含夏令时，period 跨 DST 切换日可能出现 23 小时 / 25 小时日；须在 001 写明「按本机墙钟分钟比较，不做时区归一」。
6. **锁序**：新线程遵守 `runtime → state`（`webui/include/tasks/start_coordinator.h:31-35`）；drain 监听者必须非阻塞（`webui/include/bus/event_bus.h:46-48`）。
7. **条目键白名单严格**（`task_queue.cpp:86-90`）：records 必须放 `gui` 内，不能新增条目级顶层键。
8. **区服映射与系统时钟**已合并，`test_game_calendar.cpp` 同时核对关卡目录与 Fight、Recruit 的派生区服。

## 9. 待决

1. **Mall 跨任务依赖**。上游在启用的 Fight 存在「某星期无开放关（当前/上次）」时禁用信用作战并打 `Mall.CreditFight.WhenOF1Warning`（`MallTaskUserControlModel.cs:210-237`）。跨条目判断仍归 [026 P2.4](026-task-form-gap-audit.md)。
2. **前端是否用 `next_due_at` 做倒计时**：建议只展示时间点，不做定时器刷新（避免引入第二个时钟）。
