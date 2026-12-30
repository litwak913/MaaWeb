# 005 · M3 前端分步总览（任务队列编辑 / 日志流 / 开始停止）

> 已归档（M3 前端已关闭）：本文件保留为历史计划快照。现行 API 与页面契约见[架构说明](../001-architecture.md)，验收见[冒烟记录](010-m3-frontend-wrapup.md)，剩余 Native 真机验证见[里程碑](../002-mvp.md#native-真机待验不阻塞-m3)。
> 分步快照：[会话层](006-m3-frontend-session.md)、[队列编辑](007-m3-frontend-queue-editor.md)、[参数表单](008-m3-frontend-param-form.md)、[日志流](009-m3-frontend-log-stream.md)。后续变更只更新现行文档。
> 决策定稿于 2026-12-23 讨论；实现中发现推翻项时，先回本文件改决策记录再动代码（AGENTS 规则）。

## 范围与非范围

范围：`/`（TaskQueue.Farming）单页承载任务队列编辑、开始/停止、运行中热改参、日志流。后端零改动；前端唯一契约级修正 = `ActiveTaskStatus.status` 补 `"stopped"`（`task_run_tracker.h` 实际五值：pending/running/completed/error/stopped）。

非范围（本系列明确不做）：

- 一键长草页相对 WpfGui 的其余缺口（队列交互、表单细化、后处理等）见 `011-taskqueue-parity.md` 分级盘点
- 截图预览 / 截图测试按钮——已归属 `004-connection-settings.md` C2，不重复立项
- Copilot 页（M4）；`Roguelike.squad` 分队下拉（MVP 使用带占位提示的文本输入框）
- 关卡清单随资源热更（`Fight.stage` 特化清单硬编码前端，漂移列 [003](../003-backlog.md)）
- 模拟器自动探测（P1，见 [004](../004-connection-settings.md) C3）

## 已定决策

| 主题 | 决策 |
| --- | --- |
| 页面 | 任务队列 + 日志同屏单页 `/`，不新增路由（`/debug` 保留工程向事件流） |
| 参数表单 | 表单 descriptor 驱动 + `(type, field)` 特化渲染器注册表；MVP 特化仅 `Fight.stage` / `Infrast.facility` / `Recruit.select·confirm` |
| 显式保存 | 显式保存（dirty 标记 + 保存按钮），不做自动保存 |
| 运行进度 | WS `task_chain`/`completed` 帧驱动链级进度与 `running` 翻转；running 期间 3s 轮询 `GET /api/status` 补 `active_tasks`，`running` 翻 false 即停轮询 |
| 长日志 | 日志长列表用已装 `@tanstack/svelte-virtual` 虚拟滚动 |
| 截图 | 截图预览不纳入（归 [004](../004-connection-settings.md) C2） |
| 未知事件 | 未知 subtask kind 直显 `what`/`why` 原文（core 输出即人读，WPF 同款），不藏进 Debug |
| 添加菜单 | 添加任务列表对齐原版 WPF `TaskQueueViewModel.TaskTypeList`（发布可见项 ∩ 后端注册表支持：StartUp / Fight / Infrast / Recruit / Mall / Award / OperProgress / Roguelike / SwitchTheme，按 WPF 顺序平铺）；卫戍协议 / 生息演算 / 仓库识别 / 干员识别 / 自动战斗等工具箱或其它页面任务不进入添加菜单（已在配置中的条目仍可展示与编辑）；`fields: []` 的型带「JSON 高级」标识 |
| 启动前保存 | dirty 时 Start 自动先 `PUT /api/tasks` 再 `POST /api/start`；保存失败 toast 并中止 Start |
| 保存接口 | 空闲与运行中统一走 `PUT /api/tasks`（params-only 变化热更，读响应 `live_indices` 出反馈）；`PUT /api/tasks/{index}/params` 留给 API 消费者（M4 托盘等） |
| 日志渲染 | 普通子任务按 `kind` 在渲染时本地化，默认隐藏原始参数；仅[012](../012-subtask-log-parity.md) 尚未迁移的条目保留参数摘要。公招标签逐项展示为徽标。`stage_drops` / `recruit_result` 使用专用卡片，公招结果展示与星级对应的标签组合，5 星及以上高亮。悬停、点击或键盘打开掉落图标与公招候选详情，浮层独立滚动、资源按需加载，日志区同一时间只开一个浮层 |
| 任务分节与错误 | 分节和汇总按类型描述符翻译链名，耗时、错误码共用徽标；汇总按链状态提示错误。`subtask_error` 展示子任务名和 `what`，与精选错误共用 `why` 翻译表，未知原因保留原文 |
| 分队 | `squad` 走文本输入，分队下拉列 backlog |
| 布局 | 桌面三栏对齐 WPF `TaskQueueView.xaml` 主网格的 `Grid.ColumnDefinitions`（左队列 + Start/Stop ｜ 中选中任务表单 ｜ 右日志），移动端上下堆叠 |

## 页面形态

三栏（WPF 同构）：左栏固定宽队列列表（选中态 master、排序、enabled、增删、LinkStart/Stop 主按钮）；中栏当前选中任务的参数表单（master-detail，所有队列类型表单不内联全展开，切换渲染对齐 WPF `TransitioningContentControl` 语义）；右栏日志流（独立滚动 + 虚拟列表）。移动端：队列 → 选中条目内联展开表单 → 日志，自上而下堆叠。

## 新增文件面

- `front/src/lib/api/tasks.svelte.ts` —— 队列会话单例（descriptors / queue / dirty / save / start / stop / 运行态）
- `front/src/lib/api/run-log.svelte.ts` —— 日志 store（App boot 启动，环形缓冲，重连即清）
- `front/src/lib/tasks/subtask-log.ts` —— 子任务文案格式化与已知 `why` 的本地化
- `front/src/lib/components/tasks/` —— queue-list / queue-item / param-form / log-view / log-card / run-summary
- `front/src/routes/index.svelte` 重写；`lib/api/types.ts` 扩展
- i18n 双语词典覆盖页面文案、字段标签与日志 kind 文案

## 验收结果

Stub 全流程通过，Native 已验证部分链。M3 已关闭，剩余真机验证见 [002](../002-mvp.md)。
