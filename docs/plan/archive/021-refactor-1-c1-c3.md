# 021 重构审查 · 已完成项归档（C1–C3）

> 来源：`docs/plan/archive/021-refactor-1.md`（`webui` 重构审查报告）。
> 完成日期：2026-12-29。三项均已修复、补回归测试并独立提交，`ctest` 全量通过。
> 归档文件不再随活计划追改；未完成的 C4+ / T* / D* 项继续见 `docs/plan/archive/021-refactor-1.md`。

## 完成记录

| 编号 | 提交 | 落地摘要 |
| --- | --- | --- |
| C1 | `e859ffa` `fix(config): validate listen type on startup before token backfill (C1)` | `load_and_init` 对主文件与 `.bak` 校验 `listen` 类型（显式非 object 且非 null 结构化拒启）；缺失/null 补默认 `host/port` 骨架再补写 `token`；`test_config.cpp` 补启动回归用例 |
| C2 | `7760226` `fix(core): protect handle lifetime during slow screencap with shared_mutex (C2)` | `CoreNative` 引入 `handle_mutex`（`shared_mutex`，锁序 `handle_mutex → mutex`）：`screencap` 持共享锁跨慢调用，`load`/`disconnect`/析构持独占锁；截图与断连并发时 `status`/`connected` 查询不阻塞，未连接时报 `409 not_connected` |
| C3 | `f540cd2` `fix(tasks): isolate TaskRunTracker rounds and filter stale terminal events (C3)` | `register_active_tasks` 原子重置上轮链状态并写入新映射；`TaskRunTracker::observe` 返回受理与否，`EventNormalizer` 对跨轮/陈旧终态直接 `Filtered` 不广播；`active_tasks_` 为空保留被动跟踪；disconnect 后 reset tracker；`test_event_normalizer.cpp` 补跨轮回归用例 |

---

# 原审查条目存档

### C1. 启动装载不校验 `listen` 类型，补写 token 时直接崩溃
- **严重度：高｜修复风险：低**
- **位置**：`webui/src/config/config_store.cpp:172-183`、`:433-506`；对比 PUT 校验 `:518-558`。
- **证据**：`load_and_init` 对存量配置只检查 `version`，不检查 `listen` 是否为对象。当 `listen` 为数字/字符串/数组时，`doc_token` 返回空串，随后 `impl_->doc["listen"]["token"] = ...`（`:499`）抛出异常且无人捕获。若 `listen` 缺失或 `null`，又会写出只有 `token` 的残缺对象并继续运行。
- **减法方案**：提取一份纯配置校验函数，供启动、`apply` 和 HTTP 预检共用；在写 `listen.token` 前保证 `listen` 是对象。非 object 的显式坏值建议走既有 `InitResult` 结构化拒启（缺失/null 保持现有默认骨架行为）。
- **逻辑说明**：仅把未捕获异常崩溃改成结构化拒启；不改变正常配置和缺字段配置的现有流程。补一条启动回归测试。

### C2. 慢截图与 `disconnect()` 重建实例并发，使用已销毁的 `AsstHandle`
- **严重度：高｜修复风险：中**
- **位置**：
  - `webui/src/http/http_api_control.cpp:333-370`
  - `webui/src/http/http_api_config.cpp:72-76`
  - `webui/src/core/core_native.cpp:342-354`、`:488-523`
- **证据**：`get_screenshot` 故意释放 `runtime_mutex` 后调 `adapter->screencap`；`CoreNative::screencap` 又快照裸 `handle` 后释放 `impl_->mutex`，再执行阻塞数秒的 `async_screencap(block=1)` 和 `get_image`。与此同时，`/api/disconnect` 或切换 `client_type` 可在锁内调用 `disconnect()`，直接 `AsstDestroy` 该句柄并 `AsstCreateEx` 重建。两处注释所称“句柄生命周期由停机序保证”只防 `~CoreNative`，防不住运行期 `disconnect`。
- **减法方案**：在 `CoreNative` 内引入专门的句柄生命周期锁（如 `shared_mutex`：截图持共享锁，销毁/重建句柄持独占锁），并写清固定锁序。不要改成截图全程持 `runtime_mutex` 或 `impl_->mutex`，否则会阻塞 `/api/status`、`/api/stop`，违背现有契约。
- **逻辑说明**：无并发时完全等价；有并发时从“偶发 UAF 崩溃”变为先截图后断开、或断开后截图返回未连接。属于必要的行为修正。

### C3. `TaskRunTracker` 无轮次隔离：旧一轮迟到终态会清掉新一轮映射并误停前端
- **严重度：高｜修复风险：中**
- **位置**：`webui/src/tasks/task_run_tracker.cpp:55-65`、`:143-260`、`:263-292`；调用点 `webui/src/tasks/task_executor.cpp:121-138`；前端放大点 `front/src/lib/api/tasks.svelte.ts:1209-1210`。
- **证据**：
  - `register_active_tasks` 只覆盖 `active_tasks_`，不清理上一轮的 `chains_` / `current_` / `run_active_`。
  - core 先发终态回调入总线、后把内部 `running` 置 false；HTTP 看到 `running()==false` 后即可开始新一轮并登记新 `task_id`，而 bus drain 可能还没消费上一轮残留的 `stopped`/`completed` 或旧 `TaskChainCompleted`。
  - `stopped`（`:253-260`）和 `completed`（`:288-292`）无条件清空 `active_tasks_`；非匹配事件还会回落到 `current_` 篡改当前链状态（`:193-197`）。旧 `stopped` 一旦继续广播，前端会直接 `markRunEnded()`。
- **减法方案**：`register_active_tasks` 收敛为原子“开始新一轮”（重置全部上轮链状态并写入映射）；终态/链事件只对属于本轮映射或链集合的事件生效（保留 `active_tasks_` 为空时的被动跟踪语义），跨轮残留终态在归一化阶段直接 `Filtered`，不要继续广播。对无 `task_id` 的 `{}` 兜底 `stopped`，可用总线队列屏障/控制项保证轮次顺序后再处理。
- **逻辑说明**：正常有序事件行为不变，只过滤跨轮污染。补“run B 登记后到达 run A 的 stopped/completed 不清 B”的回归测试。

---
