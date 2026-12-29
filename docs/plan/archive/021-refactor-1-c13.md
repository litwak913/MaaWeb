# 021 重构审查 · 已完成项归档（C13）

> 来源：[021 重构审查报告](../021-refactor-1.md)。完成日期：2026-12-30。

## 完成记录

提交 `1b7ea7a` `fix(tasks): retain only the pending auto-connect result (C13)`。

`StartCoordinator::begin` 在同一个 `state_mutex_` 临界区内提交异步连接并登记 `call_id`。MaaCore 回调只向 EventBus 入队，早到的结果由 drain 线程在登记完成后处理。`on_event` 只保存当前自动连接的 `async_call` 结果，移除了全局缓存、淘汰逻辑和无效唤醒。

worker 在收到成功或失败结果后释放 `state_mutex_`，再取 `runtime_mutex_` 并核对启动代次，避免取消后误启动。连接失败仍通过 `start_failed` 上报 `phase:"connect"` 和已有的 `why`。HTTP/WS 契约不变。

## 验证

- `test_start_coordinator.cpp` 延后启动 worker，让一次自动连接失败后再到达 12 条无关成功结果。旧实现超时仍处于 pending；修复后清除 pending、报告连接失败且不追加任务，单独重复运行 30 次均通过。
- `build` 和 `build-embed` 默认全量 CTest 均通过。指定 `MAAWEB_TEST_CORE_DIR=~/maarepl` 后两套全量测试也均通过，确认 Native 契约子集实际执行。
- 嵌入版 HTTP/WS 冒烟：Native 使用不存在的 adb 路径验证 `async_call` 的 ID、失败原因与 `starting` 复位，未连接真实设备。Stub 另验启动期间拒绝重连、取消后立即重试、旧请求晚到、队列启动与热更新、停止、手动连接及断开。两种模式均验证 SPA 回退与优雅关机。

---

# 原审查条目存档

### C13. `StartCoordinator` 先提交连接再置 pending，逼出一套全局结果缓存和淘汰补丁
- **严重度：中｜修复风险：中**
- **位置**：`webui/src/tasks/start_coordinator.cpp:61-97`、`:99-125`、`:151-225`；`webui/include/tasks/start_coordinator.h:77-110`。
- **证据**：
  - `begin` 在 `:75` 已 `submit_connect_request`，直到 `:87` 才加锁写 `pending_`/`pending_call_id_`。
  - 为接住这段窗口内早到的结果，`on_event` 把**所有** `what=="Connect"` 的结果（包括手动 connect）塞进 `results_` map + `result_order_` deque，满 8 条淘汰。若 pending 结果尚未被 worker 取走就被后续 8 个无关 Connect 结果挤出，`cv_.wait` 条件永不成立，`starting` 永久卡住。
  - `ConnectResult.why` 入缓存时恒为 `{}`，导致 `:217 if (result.why.empty())` 恒真；`cancel_pending`/`clear_pending_locked` 中的 `notify_all()` 对当前 wait 谓词无效；`clear_pending_locked` 名字带 `_locked` 却自己加锁。
- **减法方案**：把非阻塞的 `submit_connect_request` 与 `pending_`/`pending_call_id_` 的发布放在同一个 `state_mutex_` 临界区（回调经 EventBus 异步投递，drain 线程只短暂等这把锁，无锁反转），直接只保存匹配 `pending_call_id_` 的单个 `std::optional<bool> pending_result_`。删除 `results_`、`result_order_`、`ConnectResult`、8 条淘汰和无效 `notify_all()`，`_locked` 函数改名。锁序仍保持 `state_mutex_` 释放后再取 `runtime_mutex_`。
