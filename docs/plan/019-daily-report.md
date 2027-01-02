# 019 · 作战日报对齐计划（对标 MaaWpfGui）

> 基准：`MaaWpfGui/Helper/DailyReportCollector.cs`、`Helper/DailyReportStore.cs`、`ViewModels/UI/DailyReportDialogViewModel.cs`、`Views/Dialogs/DailyReportDialogView.xaml`、`Models/DailyReport/*`、`ViewModels/Items/DailyReport*`、`Configuration/Global/Gui.cs`（`DailyReportRetention`/`DailyReportChartCollapsed`）。
> 现状：[011](011-taskqueue-parity.md) P3.5 只有「每日简报：数据源 + 入口按钮/弹窗」一行；MaaWeb 无采集器、无日文件存储、无日报查看页；daemon 事件只广播/落盘 events.log，未持久化结构化战斗数据；`normalizer` 已有 `stage_drops` 等子任务事件。
> 关联：[REST/WS/配置](001-architecture.md)、[backlog](003-backlog.md)、[战斗/队列/日志](011-taskqueue-parity.md)、[子任务日志/字段](012-subtask-log-parity.md)、[资源：关卡/物品](archive/014-resource-data-api.md)、[全局设置](018-global-settings-parity.md)。
> 性质：将 WPF 作战日报作为独立切片立项，落地面向 daemon 的采集/存储/查询 API 与前端查看页。既有决策不变（D1 核心闭环优先；不进入 MVP 阻塞项）。

## WPF 事实与目标

- **采集**：只采集 `Fight` 任务链（含 DepotMaintain 生成的 Fight 单计划也按链/关卡归属）；订阅 `StageDrops`、`UseMedicine`（含 `is_expiring`）、`FightTimes`（`series`/`sanity_cost`）、碎石确认 `ProcessTask { task: "StoneConfirm" }` 等子任务及任务状态开始/完成/错误/停止，聚合为 `CombatSession`（关卡、次数、理智、系列倍率、普通/临期药、碎石、掉落明细、开始/结束时间）；零场次链不落记录；任务停止/崩溃时保留未定稿会话策略对齐（不虚构停机时长）。
- **存储**：按游戏日（各服时区 + 每日 04:00 换日，同 [014](archive/014-resource-data-api.md) 时间规则）写 `<data>/data/DailyReport/<yyyy-MM-dd>.json` 或等价数据目录；一天一文件、历史文件不可变、写入用 tmp+rename 原子替换；损坏文件改名 `.bak` 留存避免覆盖；保留档位 `Day/Week/Month/Year/Unlimited` 裁剪超期文件；连续运行跨日切换文件。
- **展示**：队列页入口按钮打开日报（可独立页面/路由）；维度 日/周/月/年/全部；日期选择/日历、统计摘要（次数/理智/药剂/碎石/掉落种类）、战斗趋势柱状图 + 药剂/碎石覆盖折线、活跃热力图、材料/关卡切换视图、掉落排名与历史最佳、低样本提示、无数据态、图表折叠状态与保留档位设置、i18n、移动端适配。

## 优先级与拆分

| 优先级 | 切片 | 主要改动面 | 说明 |
| --- | --- | --- | --- |
| **P1** | 采集器 + 日文件存储 + 查询 API | daemon | 数据正确性与隐私/损坏恢复 |
| **P1** | 日报前端查看页 + 队列页入口 + 保留档位设置 | 前端 + i18n | 对齐 WPF 核心可视化 |
| **P2** | 更多聚合/筛选/导出等增强 | 按需 | 非 MVP 阻塞 |

## P1 · 采集器与存储（daemon）

- [ ] **事件订阅与字段补齐**：在 daemon 归一化后的 `subtask` 事件上按 task_id/task_chain 采集，或由 `TaskRunTracker` 旁路收集（不得在 core 回调线程解析/落盘，遵循规则 3）；确认 [012](012-subtask-log-parity.md) normalizer 当前保留所需详情（`StageDrops` 掉落 id/数量/关卡、`FightTimes` 的 `series`/`sanity_cost`、`UseMedicine` 的 `count`/`is_expiring`、`StoneConfirm` 的信号——若当前被过滤为高频噪声需补选择性归一化/内部采集事件，不广播所有噪声给前端）。
- [ ] **会话聚合**：按 Fight 任务链/关卡拆分 session（别传复刻进新关后的消耗归属规则对齐 `DailyReportCollector`）；处理任务开始/完成/错误/`TaskChainStopped`、跨日切分、未定稿定稿；零场次不落盘；采集状态线程安全且不阻塞事件 drain（或由独立采集线程处理，队列有界）。
- [ ] **存储**：确定数据路径（建议 `<data>/data/DailyReport/`，或 `<data>/cache/reports/`，落地前同步 [001](001-architecture.md) 数据根目录约定）；原子写、损坏 `.bak`、读取失败不覆盖、按 `retention` 裁剪（保留已损坏文件的 `.bak` 策略）；日期按保留时区/鹰历规则由 [014](archive/014-resource-data-api.md) 同一时间工具计算；不在前端本地存储战斗原始数据。
- [ ] **配置域**（同步 [001](001-architecture.md)）：`gui.daily_report.retention`（`day|week|month|year|unlimited`）与 `gui.daily_report.chart_collapsed`（或独立 `daily_report` 域，按 [001](001-architecture.md) 命名统一）；修改保留档位触发裁剪并有确认/结果提示（对齐 WPF 删除确认语义）。
- [ ] **REST API**（同步 [001](001-architecture.md)）：建议 `GET /api/daily-report?from=&to=` / `GET /api/daily-report/days` 返回日/区间会话与聚合所需原始数据（或服务端聚合日/周/月/年结果）；设置保留档位走 `/api/config` 或专用端点；错误码 code 化。数据量限制/分页/超时与鉴权遵循现有 `/api` 规则。
- [ ] **测试（doctest）**：聚合规则（倍率/理智/临期药/碎石/掉落/多关拆 session）、游戏日切换/时区、原子写与损坏恢复、保留档位裁剪、零场次过滤。

**验收**：Stub 模拟 Fight 链写入当日文件，重启 daemon 后历史仍可读；跨 04:00/跨时区归属正确；损坏文件被 `.bak` 保留且不覆盖；裁剪按档位生效；事件洪峰下采集不影响任务执行与 WS 背压。

## P1 · 日报前端

- [ ] **入口**：长草页日志/操作区加入「作战日报」按钮（对齐 WPF `TaskQueue.DailyReport.OpenButton`）；可做独立路由（如 `/daily-report`）或弹层页面，移动端可用全屏页；不与队列运行态冲突。
- [ ] **视图**：维度切换（日/周/月/年/全部）+ 日期导航/日历；统计摘要；趋势柱状图 + 药剂/碎石覆盖；热力图；材料视图/关卡视图；掉落排名（按材料聚合/按关卡对比、历史最佳、低样本标记）；空态/无数据/加载失败；图表折叠状态持久化。
- [ ] **保留档位设置**：设置区选择保留档位并展示将裁剪数量/确认；保存失败提示；不静默删数据。
- [ ] **i18n/样式**：复用 WPF 文案键（`TaskQueue.DailyReport.*`）抽取到双 locale；图表使用现有 Tailwind/shadcn 体系实现（不引入重型图表库或评估后谨慎引入）；响应式/暗色主题适配。
- [ ] **数据来源**：页面只消费 daemon API；多客户端浏览器访问共享同一份日报（远程访问场景天然成立，WPF 本地文件各自一份，这是 Web 差异优势）。

**验收**：Stub 生成数日数据后页面可切换维度/日期查看统计、趋势、热力图、排名/材料视图；刷新/重连/多浏览器看到一致数据；无数据与接口失败有明确提示；`pnpm check`/`pnpm build` 通过。

## 边界与依赖

- 依赖 [011](011-taskqueue-parity.md) 的 Fight 事件字段与 [012](012-subtask-log-parity.md) 的 normalizer 详情选择性；若某些子任务事件当前被有意过滤，需在 daemon 内部采集路径补字段，而不是向 WS 广播噪声。
- 与 [015](archive/015-outbound-http-queue.md) 无直接依赖（离线本地数据）；不访问外部服务。
- 与 [003](003-backlog.md) 的关系：原 [003](003-backlog.md) 无独立日报条目；本文覆盖 [011](011-taskqueue-parity.md) P3.5 中的「每日简报」条目，落地时同步把该行改为引用本文。
- 非目标：不做云端同步、不做跨设备合并去重、不做 WPF 完全一致的像素级图表样式；不为日报单独建用户体系。
