# 027 · 统一日程内核（薄内核 + 门控 / 记录 / 预览）

> 状态：**草案，文档已同步、代码未落地**（2027-01-02 已按 §5 同步 000 / 001 / 011 / 023 / 026 / 002）。动工前按 [002](002-mvp.md) M5 流程推进。
> 基准：上游 `MaaAssistantArknights@11b8e773f0`（`src/MaaWpfGui`）；MaaWeb 现状 `webui/src/{tasks,resources,bus,config,http,app}`、`front/src/lib/{tasks,api,components/tasks}`。
> 关联：[000 决策](000-overview.md)、[001 架构](001-architecture.md)、[002 里程碑](002-mvp.md)、[011 长草页对齐](011-taskqueue-parity.md)（P2.5 执行记录 / P3.2 定时任务）、[023 资源接口（二）](023-resource-data-api-parity.md)、[026 表单缺口审计](026-task-form-gap-audit.md)（P1.1 / P1.2 / P1.6）、[018 全局设置](018-global-settings-parity.md)、[019 作战日报](019-daily-report.md)。
> 本文**推翻** [023](023-resource-data-api-parity.md) 的「daemon 不实现 `-1` 时间轮换、由前端按 `period` 选择」，落地前必须先改 [000](000-overview.md) 决策表与 [001](001-architecture.md) 契约。

## 0. 决策摘要（拟写入 000 决策表）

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
2. 把当前只服务 Fight 的启动期 gate 泛化为 per-entry 决策协议，覆盖**整条跳过 / 变体选择 / 参数门控**三类。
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
| Infrast 每周排班 | 整条跳过 | 游戏历星期 | `InfrastTaskUserControlModel.cs:736-740` | 仅存储，未生效 |
| Fight 每周排班 | 整条跳过 | 游戏历星期 | `FightTaskUserControlModel.cs:1776-1780` | 已实现（`webui/src/tasks/fight.cpp:202-208`） |
| Infrast 方案时段轮换（`PlanSelect == -1`） | 变体选择 | **本机墙钟** | `InfrastTaskUserControlModel.cs:765-789` | 前端按**浏览器**时钟解析（`front/src/lib/tasks/infrast-params.ts:336-406`） |
| Infrast 完成后自动轮换 | 事件游标 | 非时间 | `InfrastTaskUserControlModel.cs:645-665`、`Main/AsstProxy.cs:1598-1605` | 未做 |
| Mall 访好友 / 信用作战一天一次 | **参数门控** + 记录 | 游戏历 date vs `*LastTime` | `MallTask.cs:97-134`、`MallTaskUserControlModel.cs:201-264`、`AsstProxy.cs:2356-2385` | 未做；事件已归一化（`webui/src/bus/event_normalizer.cpp:263-269`） |
| Award 凭证商店月度兑换 | **参数门控**（6 个 core 键）+ 记录 | 游戏历 year+month | `AwardTask.cs:120-134`、`AwardTaskUserControlModel.cs:239-340` | 未做；`Monthly*Completed` 落 `Filtered` |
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
| 鹰历纯函数 | `webui/include/resources/stage_catalog.h:19,51-53`；`webui/src/resources/stage_catalog.cpp:241-250,353-369` | 独立自由函数，可直接复用 |
| 活动窗口状态 / stale | `webui/src/resources/activity_source.cpp:177-186,351-360` | 纯函数 + 缓存新鲜度 |
| 唯一 per-entry gate | `webui/src/tasks/fight.cpp:194-248`，宿主 `webui/src/http/http_api_control.cpp:47-121` | 只覆盖 Fight |
| 编排层 skip 判据 | `webui/src/tasks/task_executor.cpp:128-130` | 只认 `StartSelection::fights` |
| Infrast `gui` | `webui/src/tasks/task_queue.cpp:142-161` | 只对 Fight / Recruit 归一化，Infrast 零校验 |
| 配置写回先例 | `webui/src/config/config_store.cpp:579-603`（`update_third_party_id_if_empty`）、`:628-651`（`apply_task_queue`） | 事件线程写回 / 部分更新范式 |
| 记录写回范式 | `webui/src/tasks/report_handler.cpp:66-136` | drain 只入槽 + 独立 `jthread` 写盘 |
| 前端时间依赖 | `front/src/lib/tasks/infrast-params.ts:336-406`、`front/src/lib/api/tasks.svelte.ts:830-832`、`front/src/lib/components/tasks/infrast-plan-field.svelte:64` | 浏览器本地时钟 |

**结论**：仓库目前**没有**任何定时器 / 调度器 / 执行记录实现。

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
│                   yj_date_key / yj_week_key / yj_month_key、next_yj_day_ms、
│                   墙钟 local_date / local_minute / tz_offset_minutes
├── rule            原语：weekly_gate(days, iso_day)、period_pick(periods, wall_minute)、
│                   record_due(record, calendar, policy)
├── records         记录 JSON 形态、规范化、清除语义、客户端隔离
└── preview         聚合为 API 负载（注入 catalog / depot / plan 快照）
```

`tasks/` 侧（依赖 `schedule`）：

```
├── entry_decision  EntryDecision 协议 + evaluate_selection()（按 type 分派）
├── fight.cpp       迁入决策协议（行为与 kind 不变）
├── infrast.cpp     新增周排班 gate + 方案时段 pick + normalize_infrast_gui
├── mall.cpp        新增每日一次参数门控
├── award.cpp       新增月度参数门控
└── record_writer   bus 监听者（drain 只入槽）+ 独立 jthread 写盘
```

顺带收敛重复实现：`server_for_client_type`（`webui/src/resources/stage_catalog.cpp:78-93` 与 `webui/src/tasks/task_registry.cpp:242-253`）、`system_now_ms`（`webui/src/resources/stage_catalog.cpp:95-100` 与 `webui/src/bus/event_normalizer.cpp:294-299`）。`resources/stage_catalog.h` 保留 `resources::yj_day_*` 兼容别名，避免一次性改所有调用点。

### 3.2 时间基准

| 用途 | 基准 | 实现 |
| --- | --- | --- |
| 周排班、每日 / 每月 / 每周记录、关卡 `open_days` | 游戏历 | `client_utc_offset_hours`（Official/Bilibili/txwy=+8、YoStarJP/KR=+9、YoStarEN=−7、未知回落 +8）+ 04:00 换日 |
| Infrast 方案时段 | **daemon 本机墙钟** | 本机 `local_minute`（含 DST），闭区间 `start <= now <= end` |
| 活动窗口 / 资源收集 | 数据 | `StageActivitySource` 解析出的 epoch ms |
| 预览 `next_due_at` | 游戏历换日时刻 | `next_yj_day_ms`（按客户端偏移换算） |

`next_due_at` 语义：周排班 → 下一个命中的游戏日 04:00；Mall 每日 → 下一游戏日 04:00；Award 月度 → 下一游戏月首日 04:00；period → 下一时段起点（当日剩余区间或次日首个区间）。

### 3.3 决策协议

```cpp
struct EntryDecision {
    std::string skip;                        // 空 = 执行；非空 = 稳定 kind
    std::string level = "info";              // 降级类用 warning
    nlohmann::json overrides;                // 追加前覆盖 params
    nlohmann::json locked;                   // 本轮派生值快照，运行中热更新复核
    std::optional<std::int64_t> next_due_ms; // 预览：下次可执行时刻
    std::optional<std::int64_t> next_change_ms; // 预览：变体下一次切换时刻
    std::string note;                        // 预览：命中的变体说明
};
```

改造点：

- `webui/include/tasks/task_executor.h:40-45`：`StartSelection::fights` → `decisions`（`std::map<std::size_t, EntryDecision>`）。
- `webui/src/tasks/task_executor.cpp:128-130`：skip 判据改为查 `decisions`。
- `webui/src/tasks/queue_control.cpp:61-81`：`fight_run->accepts(entry)` → `decision.accepts(entry)`；`dispatch` 的冻结值 apply 同步。
- `webui/src/http/http_api_control.cpp:47-121`：`prepare_fights` → `prepare_decisions`，按 type 分派；`publish_skip` 与 `skipped_indices` 语义不变。

**关键扩展**：Mall / Award 是**参数门控**——`skip` 为空但 `overrides` 改写 params，且 `locked` **必须包含被门控的 params 键**，否则运行中热更新会把 `credit_fight` 改回 `true`。

### 3.4 各任务策略

| 任务 | 规则 | 基准 | 产出 |
| --- | --- | --- | --- |
| Fight | 迁入，行为与 kind 不变 | 游戏历 + 活动窗口 + 库存 | 现有 4 种 skip（`fight_skipped_weekly_schedule` / `fight_skipped_no_open_stage` / `fight_inventory_unavailable` / `fight_inventory_enough`）+ `stage` / `drops` / `medicine_expire_days` |
| Infrast 周排班 | `gui.infrast.use_weekly_schedule` + `weekly_schedule`（ISO 1–7 数组） | 游戏历星期 | 整条 skip `infrast_skipped_weekly_schedule`（复用 WPF 键 `Infrast.SkippedWeeklySchedule`）；新增 `normalize_infrast_gui`（`task_queue.cpp:142-161` 目前对 Infrast 零校验） |
| Infrast 方案时段 | `gui.infrast.plan_auto == true` → 用 `InfrastPlanStore` 已解析的 `period`（`webui/include/resources/infrast_plan_store.h:22-32`）求 `plan_index`；命中闭区间，否则回落首项并告警（对齐 `Infrast.Custom.FileHasPlanNoPeriod`） | daemon 本机墙钟 | `overrides.plan_index`；`note` 给方案名与时段；`next_change_ms` 给下一时段起点。`InfrastPlanResolver`（`webui/include/tasks/infrast.h:16-25`）需扩展暴露 periods。**`plan_auto` 优先于已写死的 `params.plan_index`**（兼容旧配置）。`start > end` 校验报错（D27c） |
| Mall 每日一次 | `gui.mall.credit_fight_once_a_day`（默认 `true`）、`visit_friends_once_a_day`（默认 `false`）+ records | 记录 `yj_day` < 当前游戏日 | `overrides.credit_fight` / `visit_friends` 置 `false` + `locked`；无专门 skip 日志（对齐上游静默降级），但预览 `note` 说明原因 |
| Award 月度兑换 | `gui.award.{green,yellow,red}_ticket_store` + 子项 + records | 记录 `yj_month` < 当前游戏月 | 门控 **6 个 core 键**：`green_ticket_floor1`、`green_ticket_floor2_headhunting_permit`、`green_ticket_floor2_recruitment_permit`（依赖 floor1）、`yellow_ticket_headhunting_permit`、`yellow_ticket_module_data_block`、`red_ticket_module_data_block`。三个 `*_ticket_store` 是 GUI 开关，**不发送 core**（[026 P2.5](026-task-form-gap-audit.md) 修正）。descriptor 新增 6 键并标 `runtime_editable=false`；改子项清空对应记录 |

### 3.5 执行记录

```json
"gui": {
  "mall": {
    "credit_fight_once_a_day": true,
    "records": {
      "credit_fight": { "client_type": "Official", "yj_day": "2027-01-02", "at_ms": 1767408000000 }
    }
  }
}
```

- 键：`yj_day` / `yj_month` / `iso_week`（游戏历）+ `client_type`（隔离）+ `at_ms`（展示/审计）。
- **due 判定**：记录缺失、形态非法或 `client_type` 不匹配 → 视为未完成（fail-open，对齐上游）。`yj_day` / `yj_month` / `iso_week` 与当前游戏历键比较。
- **daemon 独占写（D27b）**：`validate_task_entry` 允许 `gui.<task>.records` 存在但**忽略请求值**；`ConfigStore::apply_task_queue`（`config_store.cpp:628-651`）与 `apply`（`:605-626`）在合并时用 daemon 现有 records 覆盖请求中的 records（按 index + type 对应）。`same_queue_structure` 不比较 `gui`，写回不触发结构锁。
- **清除语义**：前端复制任务 / 导入配置时剥离 `records`；daemon 不接受外部写入即天然清空。
- **写回**：`tasks/record_writer` 监听 bus（drain 线程，非阻塞入槽），独立 `jthread` 调新增 `ConfigStore::apply_task_records(index, patch)`（仿 `update_third_party_id_if_empty`：持 ConfigStore 锁 → `write_atomic_json(make_bak=true)` → 成功才更新内存）。仅非 tool 轮次写回；用 `TaskRunTracker` 的 `task_id → index` 映射定位；跨轮迟到事件由 tracker 拒绝（`observe_` 返回 `false` → `Filtered`）。
- **停机序**：`record_writer.reset()` 必须在 `event_bus->request_stop_and_drain()` 之后（`webui/src/app/daemon_app.cpp:325-330`）。

### 3.6 事件

| 事件 | 现状 | 本轮 |
| --- | --- | --- |
| Mall `StageDrops-Stars-3` / `StageDrops-Stars-Adverse` → `credit_fight_completed` | 已有（`event_normalizer.cpp:263-266`） | 用于写回 `records.credit_fight` |
| Mall `VisitLimited` / `VisitNextBlack` → `visit_completed` | 已有（`:267-269`） | 用于写回 `records.visit_friends` |
| Award `Monthly{Green,Yellow,Red}TicketCompleted` | 落 `Filtered` | **新增 `classify_process_task` 分支**（`:222-275`），读 `details.details.task`；`*Underfunded` / `YellowTicketBalanceUnrecognized` → warning kind，不写回 |
| `task_chain(completed)` | 已有 | 兜底信号（精度低，仅在 Award 事件缺失时考虑） |

Stub 需回放 Award 月度事件，否则 P2 无法在 Stub 下验收。

### 3.7 预览 API

`GET /api/schedule/preview?mode=all|once|from_here&index=N`（无 body，鉴权同 `/api`）：

```json
{
  "now": 1767408000000,
  "client_type": "Official",
  "yj": { "day": "2027-01-02", "week": "2027-W01", "month": "2027-01", "day_of_week": 5, "next_day_at": 1767494400000 },
  "wall": { "local_date": "2027-01-02", "local_minute": 570, "tz_offset_minutes": 480 },
  "entries": [
    { "index": 0, "type": "Infrast", "run": true, "skip": "", "level": "info",
      "overrides": { "plan_index": 1 }, "note": "方案 B（08:00–12:00）",
      "next_due_at": null, "next_change_at": 1767422400000 }
  ],
  "all_skipped": false
}
```

约束：只读、不写配置、不触发 core；取 catalog / depot 快照时**不得持 `runtime_mutex`**（`http_api_control.cpp:81-89` 已有先例）；core 未就绪时库存类决策降级为 `fight_inventory_unavailable`（`503 core_not_ready` 仅在无法判定时返回）。

启动响应扩展：`202 {started, skipped_indices, decisions:[{index, skip, level}]}`，保留 `skipped_indices` 兼容现有前端（`front/src/lib/api/tasks.svelte.ts:980`）。

### 3.8 配置 schema

无新顶层键；全部落在 `task_queue[].gui.*`（`version` 不 bump，D27d）：

| 段 | 字段 |
| --- | --- |
| `gui.infrast` | `use_weekly_schedule`(bool)、`weekly_schedule`(int[]，1–7)、`plan_auto`(bool)、`rooms`(现有) |
| `gui.mall` | `credit_fight_once_a_day`(bool, 默认 true)、`visit_friends_once_a_day`(bool, 默认 false)、`records.{credit_fight,visit_friends}` |
| `gui.award` | `{green,yellow,red}_ticket_store`(bool)、`green_ticket_floor1`、`green_ticket_floor2_headhunting_permit`、`green_ticket_floor2_recruitment_permit`、`yellow_ticket_headhunting_permit`、`yellow_ticket_module_data_block`(bool)、`records.{green,yellow,red}` |

`webui/src/tasks/task_queue.cpp:142-161` 的 gui 分支新增 Infrast / Mall / Award 归一化（范式 `normalize_fight` / `normalize_recruit_gui`）；`gui` 未知键继续透传。

## 4. 前端改动

- 删除 `front/src/lib/tasks/infrast-params.ts:388-406`（`resolveAutoPlans`）与 `front/src/lib/api/tasks.svelte.ts:830-832`、`:839`、`:950` 的保存/启动前写回；`plan_auto` 只存布尔，`params.plan_index` 由 daemon 解析。
- `front/src/lib/components/tasks/infrast-plan-field.svelte:64` 不再用 `new Date()`，改用 preview 的 `wall` / `note` / `next_change_at`。
- 移除「暂未生效」提示：`front/src/lib/components/tasks/infrast-form.svelte:327` 与 i18n `Web.Infrast.WeeklyNotEnforced`（`front/src/lib/i18n/locales/zh-cn.ts:752`）。
- 新增 `front/src/lib/api/schedule.svelte.ts`（preview 客户端）；队列条目展示「本次跳过 + 原因 + 下次可执行」。
- 新增 `Web.Schedule.*` 文案（`zh-cn` + `en-us`），复用 WPF 键 `Infrast.SkippedWeeklySchedule`、`TaskQueue.Award.MonthlyExchange.*`、`Infrast.Custom.FileHasPlanNoPeriod`。

## 5. 文档同步清单（先于代码）

| 文档 | 改动 |
| --- | --- |
| `000-overview.md` | 决策表新增 D27 / D27a–D27f（见 §0）；修改规程要求先改表再动代码 |
| `001-architecture.md` | 分层表加 `schedule/`；REST 表加 `GET /api/schedule/preview`；状态与启停补 `decisions`；任务级 GUI 状态补 `gui.infrast` / `gui.mall` / `gui.award` 契约；事件流补 Award kind 与记录写回；配置 schema 补字段并写明「records 由 daemon 独占写」与「`version` 不 bump」；写明 Infrast 同一任务两套时间基是有意为之 |
| `023-resource-data-api-parity.md` | **推翻**「daemon 不实现 `-1`、由前端解析」：改为 daemon 按本机墙钟解析 `gui.infrast.plan_auto`；`params.plan_index` 仅在 `plan_auto` 缺省时生效；`start > end` 校验报错 |
| `011-taskqueue-parity.md` | P2.5 指向本文；P3.2 标注「复用本文内核，触发器后置」；P2.2 实施记录补「周排班与时段已由 daemon 生效」；P2.4 Award 修正「core 只读 6 键」 |
| `026-task-form-gap-audit.md` | P1.1 / P1.2 / P1.6 标记「由 027 覆盖」；P1.2 的「取舍说明」改为「已重开 023 契约」 |
| `002-mvp.md` | 新增里程碑（如 M5 · 日程内核）P0 / P1 / P2 条目与验收标准 |
| `003-backlog.md` | 无需改动（定时器仍在 011 P3.2） |

**同步状态（2027-01-02）：上表六项已全部落地**（000 决策表 D27 / D27a–D27f；001 分层、REST 表、状态与启停、任务级 GUI 状态、事件流、基建方案联动、配置 schema 与新增「日程内核、决策协议与执行记录」小节；023 契约重开；011 P2.2 / P2.4 / P2.5 / P3.2；026 覆盖说明与 P1.1 / P1.2 / P1.6 处置；002 M5.0–M5.2 里程碑）。`003-backlog.md` 的独立计划索引尚未加入本文，需要时单独补一行。

## 6. 测试计划（doctest）

| 文件 | 覆盖 |
| --- | --- |
| `webui/tests/test_game_calendar.cpp`（新） | 各客户端时区、跨 04:00、`yj_date/week/month` 键、`next_yj_day_ms`、墙钟分钟 |
| `webui/tests/test_entry_decision.cpp`（新） | Fight 迁移后行为不变；Infrast 周排班 skip；period 命中 / 回落 / `start > end` 拒绝；Mall / Award 参数门控与 `locked` |
| `webui/tests/test_records.cpp`（新） | due 判定、客户端隔离、形态非法 fail-open、复制清空、PUT 覆盖保护 |
| `webui/tests/test_http_server.cpp`（补） | preview 只读 / 鉴权 / 不写配置 / `all_skipped` |
| `webui/tests/test_event_normalizer.cpp`（补） | Award 月度 kind |

必须原样通过：`test_tasks.cpp:594-630,676-797,891-945`、`test_start_coordinator.cpp:760-824`、`test_stage_catalog.cpp:171-185,268-357`、`test_infrast_plans.cpp`（period 校验）、`test_activity_source.cpp:834-861`。Native 门控子集不涉及（无 core 交互）。

## 7. 分期与验收

| 阶段 | 内容 | 验收 |
| --- | --- | --- |
| **P0** 纯重构 | 抽 `schedule/game_calendar`（`resources` 保留别名）；`EntryDecision` 泛化并迁入 Fight；只读 preview 端点 | 现有 ctest 全绿；preview 与启动决策逐条一致（同一 evaluate）；零配置写入；无行为变化 |
| **P1** 补齐已有字段语义 | Infrast 周排班生效 + 方案时段 daemon 解析 + `normalize_infrast_gui` + 前端去浏览器时钟 | 三模式显隐不变；周排班按游戏历星期跳过并出 `infrast_skipped_weekly_schedule`；period 命中 / 回落对齐上游；浏览器时区 ≠ daemon 时区时结果一致；运行中改 `gui.infrast` 派生值被 `locked` 拒绝；[026](026-task-form-gap-audit.md) P1.1 / P1.2 关闭 |
| **P2** 执行记录 | Mall 每日 + Award 月度 records + 事件写回 + 复制清空 + 客户端隔离 + Award 归一化 kind + descriptor | 跨游戏日 / 跨游戏月重复启动按记录门控；复制任务与导入配置记录清空；切换客户端不误跳过；运行中 `PUT /api/tasks` 不覆盖并发回写；Award `Underfunded` 不写回；[026](026-task-form-gap-audit.md) P1.6 关闭 |

## 8. 风险

1. **记录写回 vs 整份 PUT**（最大风险）：`ConfigStore::apply` 整份替换、`apply_task_queue` 只换 `task_queue` 槽位；合并逻辑必须覆盖两条路径，且 `PUT /api/config` 与 `PUT /api/tasks` 都要测。
2. **Award 无事件信号**：需新增归一化规则并确认 Stub / Native 都会发 `Monthly*Completed`；否则只能退化到 `task_chain(completed)`（会把「凭证不足」误记为已完成）。
3. **`skipped_indices` / 409 语义**：Mall / Award 是参数门控，不改变是否跳过；Infrast 周排班新增整条 skip，全部跳过仍 409（保持现状）。
4. **`runtime_mutex` 不得在网络路径持有**：preview 与启动一样要在取 catalog / depot 时解锁。
5. **墙钟 DST**：本机墙钟含夏令时，period 跨 DST 切换日可能出现 23 小时 / 25 小时日；须在 001 写明「按本机墙钟分钟比较，不做时区归一」。
6. **锁序**：新线程遵守 `runtime → state`（`webui/include/tasks/start_coordinator.h:31-35`）；drain 监听者必须非阻塞（`webui/include/bus/event_bus.h:46-48`）。
7. **条目键白名单严格**（`task_queue.cpp:86-90`）：records 必须放 `gui` 内，不能新增条目级顶层键。
8. **两份 server 映射 / `system_now_ms`**：内核收敛为一份时需回归 `stage_catalog` 与 `task_registry` 的派生注入。

## 9. 待决

1. **Mall 跨任务依赖**：上游在启用的 Fight 存在「某星期无开放关（当前/上次）」时禁用信用作战并打 `Mall.CreditFight.WhenOF1Warning`（`MallTaskUserControlModel.cs:210-237`，枚举全部 7 天周计划）。内核已具备队列上下文与游戏历，建议纳入 **P2**，需确认是否接受「跨条目读取队列」进入决策协议。
2. **前端是否用 `next_due_at` 做倒计时**：建议只展示时间点，不做定时器刷新（避免引入第二个时钟）。
3. **Award 事件在 Stub 的回放形态**：需与 `core_stub` 的 Award 链回放对齐后再定 kind 命名。
