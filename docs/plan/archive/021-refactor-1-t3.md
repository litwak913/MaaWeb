# 021 重构审查 · 已完成项归档（T3）

> 来源：[021 重构审查报告](../021-refactor-1.md)。完成日期：2026-12-30。测试提交：`e3f2cb3`。

## 完成记录

- `test_start_coordinator.cpp`：验证 `begin` 遇到 `InvalidTouchMode`、`InvalidExtras`、`SubmitFailed` 时同步返回对应错误，清除调用 ID，不进入 pending，不追加任务。
- 自动连接成功后，逐项验证 `start_task_queue` 的六种失败在 EventBus 广播端产生且仅产生一条 `start_failed`，核对 `phase:"start"`、错误码及可选字段。追加失败时用禁用项区分原队列下标与追加顺序；追加或启动被拒后验证连接保留、待跑队列和活动任务映射清空。
- [C2](021-refactor-1-c1-c3.md)：`test_core_adapter.cpp` 通过 `CoreNative` 动态装载测试专用的 `slow_core.cpp`。分别在刷新和取图时暂停，验证状态查询可用、断连等待截图完成、重建后处于未连接状态。该用例随默认组运行，无需真实设备。生产代码未改动。

## 验证

- Linux `build` 与开启测试的 `build-embed` 均构建成功。设置 `MAAWEB_TEST_CORE_DIR="$HOME/maarepl"` 后，两套构建的默认组各 116 个用例通过，真实 Native 组各 2 个用例运行通过。未连接真实设备，未在 Windows 或 macOS 实测。
- 慢截图回归用例连续运行 100 次通过。在临时构建中移除 `CoreNative::screencap` 的句柄共享锁后，该用例检出提前断连并失败。

---

## 原审查条目存档

### T3. 真正容易出 bug 的纯逻辑反而零单测，线上缺陷在 1270 条断言全绿下存在
- **严重度：中｜修复风险：低**
- **位置与缺口**：
  - `test_tasks.cpp` 已覆盖 [C15 队列读取与热更新](021-refactor-1-c15.md)、[C11 部分下发被拒与写盘失败后的补偿](021-refactor-1-c11.md)。
  - `webui/src/tasks/start_coordinator.cpp:263-292`：自动连接成功后 `start_task_queue` 失败 → WS `start_failed {phase:"start", ...}` 这一 001 明确契约完全没测；现有 `test_start_coordinator.cpp` 只测了成功、`phase:"connect"` 失败、取消、未配置。`begin` 的三个提交失败枚举分支也无断言。
  - C1–C6、C9、C12 的最小复现中，C1、C3–C6、C9 和 [C12 连接字段校验](021-refactor-1-c12.md) 已补回归测试，C2 仍缺覆盖。
- **减法方案**：复用 `test_task_executor.cpp` 已有的注错 Stub 模式直接测 `StartCoordinator`，其余回归用例随对应修复补齐。
