# 021 重构审查 · 已完成项归档（C18）

> 来源：[021 重构审查报告](../021-refactor-1.md)。完成日期：2026-12-30。

## 完成记录

提交 `7a01a9f` `refactor(webui): decouple event normalization from task tracking (C18)`。

- `bus/event.h` 集中定义事件和归一化结果。`EventBus` 持有归一化器，`app` 将 `TaskRunTracker::observe(std::string_view type, nlohmann::json& payload)` 注入为观察回调。
- drain 线程在分发 `task_chain`（除 `extra`）和 `completed` 前统一调用回调。跟踪器更新状态、补全负载并拒绝陈旧事件。`SwitchTheme` 仅在汇总或无 ID 停止获接受后清空整轮缓存。HTTP/WS 契约不变，事件流已同步到 [001](../001-architecture.md)。

## 验证

- Linux `build` 和 `build-embed` 的 Ninja 编译依赖均确认 `bus` 和 `tasks` 没有直接或间接包含对方头文件。
- 两种构建的默认全量 CTest 均通过。设置 `MAAWEB_TEST_CORE_DIR=~/maarepl` 后再次全量运行，每套通过 115 个用例、1648 条断言；MaaCore 日志确认 Native 契约子集实际执行。
- 回归测试覆盖拒绝事件不广播、不落盘、不通知监听者，`extra` 正常透传，迟到汇总保留本轮主题，无 ID 停止补齐当前链并清理主题。Stub 六链回放经 `publish_raw` 和后台 drain 验证。
- 两种构建的 HTTP/WS 冒烟均通过。Stub 验证 `Fight`、`Award` 的运行快照、自然完成汇总、重启后手动停止及断开；Native 用不存在的 adb 路径验证异步连接失败回传。核对 WS 任务事件、异步结果与 `events.log` 一致，并验证优雅关机。未连接真实设备或执行游戏任务。

---

# 原审查条目存档

### C18. `bus` 与 `tasks` 双向耦合，`EventNormalizer` 名义纯转换、实则暗改 tracker
- **严重度：中｜修复风险：中**
- **位置**：`webui/include/bus/event_normalizer.h:12-14,51-61`；`webui/include/tasks/task_run_tracker.h:12-14,34`；`webui/src/bus/event_normalizer.cpp:3,375,433`；`webui/src/tasks/task_run_tracker.cpp:3`；对照 `docs/plan/001-architecture.md:54`“bus 不感知 tasks”。
- **证据**：`EventNormalizer` 直接持有并调用 `tasks::TaskRunTracker&`，而 `TaskRunTracker::observe` 又接收 `bus::Event&`，模块级形成 `bus ↔ tasks` 环；tracker 的状态迁移藏在 normalizer 的不同分支里，读者不逐行看实现不知道哪些事件会改 tracker。
- **减法方案**：
  - `TaskRunTracker::observe` 改收 `(std::string_view type, nlohmann::json& payload)`，移除 `tasks → bus` 头依赖；`Event` 留在 `bus` 基础事件类型头中。
  - `EventNormalizer` 不直接绑具体 `TaskRunTracker` 类型，改由 `app` 注入一个观察回调（或在总线前处理管线里显式串接 `normalize` 与 `tracker.observe`），让依赖单向化、副作用显式化。若暂不做此代码重构，`001:54` 必须先按现状如实改写，不能再声称单向。
