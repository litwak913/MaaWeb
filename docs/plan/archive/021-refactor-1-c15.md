# 021 重构审查 · 已完成项归档（C15）

> 来源：[021 重构审查报告](../021-refactor-1.md)。完成日期：2026-12-29。

## 完成记录

提交 `21fcbd4` `refactor(tasks): share queue reads and live parameter updates across HTTP endpoints (C15)`。

`normalized_current_queue` 统一从配置快照读取队列。单条和批量热更新共用 `apply_live_task_params`，显式传入运行中的 adapter 引用与客户端类型。单条对启用且活动的任务照常下发，参数未变也返回 `live: true`；批量先检查结构，再跳过未变项。`queue_error_reply` 将已存队列损坏映射为 500、结构锁定和 core 拒绝映射为 409。请求校验错误仍为 400。

- `test_tasks.cpp` 覆盖旧配置、队列与条目错误、派生字段注入、批量跳过未变项和中途拒绝。部分下发后的回滚仍由 C11 跟踪。
- `build` 与 `build-embed` 全量 CTest 通过。未设置 `MAAWEB_TEST_CORE_DIR`，Native 子集未启用。
- Stub 冒烟：对比重构前后 38 组 HTTP 响应，状态码一致、响应体逐字节相同。覆盖队列缺席、`null`、损坏、自动连接与直接启动、单条和批量热更、结构锁定、停止、断连和关机。另确认 WebSocket 收到 `task_chain`。

---

# 原审查条目存档

### C15. 热更与队列读取已有共享层，HTTP 又平行手抄了一遍
- **严重度：中｜修复风险：中**
- **位置**：
  - 重复读队列：`webui/src/http/http_api_tasks.cpp:25-41`、`:72-76`、`:128-132`，`webui/src/http/http_api_control.cpp:205-220`；现成函数 `webui/src/tasks/queue_control.cpp:16-42`。
  - 单条热更平行实现：`http_api_tasks.cpp:146-170` 对照 `queue_control.cpp:44-91`。
- **证据**：`normalized_current_queue` 已存在，但 `get_tasks` 和 `/api/start` 又手写同样的 `task_queue` 提取、`validate_task_queue` 与 500 映射。`put_task_params` 又手写单条版热更，`apply_live_param_changes` 内部还重复做调用方已查过的 `running()`/`core_adapter != nullptr` 检查，并对已规范化队列写 `.contains("params")` / `!is_boolean() 视为 true` 三重兜底（同样三份“非布尔视为 true”见 `task_queue.cpp:149`、`task_executor.cpp:40-42`）。
- **减法方案**：
  - 三处读取统一走 `normalized_current_queue` + `queue_error_reply(500, ...)`（输出逐字节相同）。
  - 在 `queue_control` 提取单条热更内部步骤供单条接口和批量循环共用；批量独有的 `params == current_params` 跳过留在批量外层，**保留**单条接口“参数未变也下发并返回 `live:true`”的现状。
  - `apply_live_param_changes` 改为 `MaaCoreAdapter&`，去掉 `client_type = "Official"` 默认参数，直接读规范化字段；`queue_error_reply` 的状态码由错误类型/上下文明确映射，不让 5 个调用点各自传常数。
