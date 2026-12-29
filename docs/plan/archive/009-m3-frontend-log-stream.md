# 009 · M3 前端 · 日志流

> 前置：006（会话 run 状态）；与 008 无依赖，可并行。基准：归一化 WS 契约——信封 `{type, data}`（`ts` 在 payload 内）；`subtask` 七键负载（`ts/task_chain/task_id/kind/level/params/source`，未知 ExtraInfo 另带 `details`）；`task_chain` 五 action（completed/error/stopped 带 `duration_ms`，error 带 `error_kind`，extra 展平 `what/why/params`）；`completed` 仅自然完成发（Stop 路径没有，勿伪造）；subtask/heartbeat 可丢背压；WS 重连无快照重放。store 模式对齐 `debug-events.svelte.ts`（环形缓冲 + 非 online→online 真转移清空 + `untrack`）。
> 产出：右栏日志流（虚拟滚动 + kind 文案 + 两处特化 + 链分节 + 汇总卡）。

- [x] **run-log.svelte.ts store**：App boot 启动（`App.svelte` 与 debugEvents 同点位）；订阅 `subtask` / `task_chain` / `completed` 生成渲染条目 `{id, at, level, kind, message: Message, params, details?}`；环形缓冲 1000；WS 真 online 转移清空重记（subtask 可丢，缺口属预期不试图补）。
- [x] **log-view 虚拟列表**：`@tanstack/svelte-virtual`（依赖已装）；near-bottom 跟随（复用连接页滚动 effect 习惯：依赖列表长度 + 距底 <48px 时 microtask 滚底）+ 用户上滑暂停跟随、回底部恢复；level 四色（info/success/warning/error）。
- [x] **log-card 统一渲染**：时间戳（`formatClock`）+ kind 文案（`Web.Log.Kind.*` 约 30 键双语：stage_drops / sanity_before_stage / fight_times / enter_facility / recruit_result / mission_started / battle_started / stone_used / game_drop / recruit_confirmed / start_game_failed / check_stage_invalid / subtask_error / core_event 等；概念对齐 WPF 处复用其键）+ params 扁平摘要；`core_event` / 未知 kind 直显 `what`（+`why`）原文（Q7）。
- [x] **两处特化**（Q11）：`stage_drops` 掉落单行统计（`params.stats[]` 汇总）；`recruit_result` 干员行（`level>=5` 高亮）。
- [x] **链分节与汇总**：`task_chain` 帧渲染分节标题（start / completed / error / stopped + `duration_ms`、`error_kind`；extra 渲染 `what`/`why` 行）；`completed` 帧渲染 `run-summary` 卡（`finished_tasks` / `duration_ms` / `chains[]` 逐链状态）。

**验收**：Stub 六链回放下日志滚动流畅（千条级无明显卡顿、虚拟列表内存稳定）；`--core-dir ~/maarepl` native 真跑 `StartUp → Fight` 观察掉落卡与链分节；断连重连日志清空重记、会话进度态不跳变。
