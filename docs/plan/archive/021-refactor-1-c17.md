# 021 重构审查 · 已完成项归档（C17）

> 来源：[021 重构审查报告](../021-refactor-1.md)。完成日期：2026-12-29。

## 完成记录

提交 `c8ffb60` `fix(core): align Stub and Native task parameter contracts and share task types (C17)`。

- `append_task` 与 `set_task_params` 共用 `core/task_contract.h` 的 `normalize_params_object`。两种实现均将 `null` / `discarded` 视为 `{}`，保留对象，拒绝其余类型。Native 继续由 MaaCore 检查任务类型和字段。
- Stub 和任务注册表共用 `kTaskTypes`。Stub 只保存当前任务 ID，排队时可替换参数，出队后受理改参但保持当前回放脚本。接口注释和 [001](../001-architecture.md) 已同步。
- 两种实现运行同一组任务参数断言。Stub 另验 `StageDrops` 的实际关卡，删除双份类型名单的对照测试。

## 验证

- `build` 与 `build-embed` 构建、全量 CTest 均通过，每套 112 个用例、1555 条断言。设置 `MAAWEB_TEST_CORE_DIR=~/maarepl`，两套均已运行 Native 安全子集；MaaCore 日志确认空参数以 `{}` 传入。未连接真实设备或执行游戏任务。
- 两种构建的 Stub 冒烟均通过。`GET /api/tasks/types` 与重构前逐字节一致。两条 `Fight` 运行期间分别修改当前链和排队链，WebSocket 回报关卡 `CE-6`、`AP-5`，配置保存 `LS-6`、`AP-5`。另验连接、自然完成、再次启动、停止、断开和关机。

---

# 原审查条目存档

### C17. Stub 与 Native 的 Adapter 契约双向漂移，测试只把 Stub 局部规则当公共契约
- **严重度：中｜修复风险：中**
- **位置**：
  - `append_task`：`webui/src/core/core_stub.cpp:672-679` vs `webui/src/core/core_native.cpp:405-412`（Native 做 null→`{}`，Stub 原样存 null）。
  - `set_task_params`：`core_stub.cpp:682-705` vs `core_native.cpp:421-430`（Stub 额外拒绝非 object，Native 直接透传）。
  - Stub 死写：`core_stub.cpp:447-459`、`:701-703` 把运行中改参写进 `active_task->params`，之后该 `params` **从不被读取**，脚本在链首已用旧副本建好——返回 `true` 但实际无效果。
  - 类型名单双源：`core_stub.cpp:21-42` 手写 20 型 `kKnownTaskTypes`，`task_registry.cpp` 又维护同 20 型表。
- **减法方案**：
  - 先统一 `maa_core_adapter.h` 上的 `params` 契约（建议 null/`discarded` → `{}`，非 object 两实现均拒绝），Native/Stub 用同一个 3 行 `normalize_params_object` 小函数。`append_task` 只透传 object 给 core 既符合现有上层调用，也避开 core 对非 object 参数的不确定性。
  - 删除 `active_task` 整个 `PendingTask` 深拷贝，改为只存 `active_task_id`（或 `optional<TaskId>`）；接口注释如实说明 Stub 已生成的回放脚本不随运行中改参重排，不要继续假装改了 params 就生效。
  - 20 个发布类型名收为一份常量表（如放 `core/maa_core_adapter.h`，由注册表规格表引用或校验覆盖），删掉 Stub 私有副本。
