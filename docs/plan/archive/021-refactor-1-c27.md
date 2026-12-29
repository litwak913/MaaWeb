# 021 重构审查 · 已完成项归档（C27）

> 来源：[021 重构审查报告](../021-refactor-1.md)。完成日期：2026-12-30。提交：`509acf7`。

## 完成记录

- `StartCoordinator::begin` 直接返回 `ConnectSubmitError`。HTTP 与 WS `start_failed` 共用 `start_queue_error_code` 和 `StartQueueResult::error_params()`，HTTP 预检与实际启动共用响应逻辑。
- 仅在自动连接前额外预检选区，找到第一条可执行任务即停止，不分配任务指针列表。执行器按原下标追加任务，在 `start()` 前登记活动映射，保留失败回滚。
- 启动成功后由执行器统一记录数量和 `type#id` 列表。结果只保留错误和失败定位，调用方必须传入跟踪器引用和客户端类型。

## 验证

- Linux `build` 和 `build-embed` 均构建通过。设置 `MAAWEB_TEST_CORE_DIR="$HOME/maarepl"` 后，两套 CTest 各通过 117 个用例、1850 条断言，包含实际执行的 Native 契约与真实公招资源测试（2 个用例、66 条断言）。未连接真实设备或运行游戏任务。
- HTTP 回归测试覆盖连接前后选区错误、缺少连接配置、追加和启动失败。执行器测试对照 Stub 回调核验活动映射中的任务顺序和 ID。
- 两种构建均在隔离目录通过 Stub HTTP/WS 冒烟：自动连接失败事件、自动连接后单跑禁用项、重复启动拒绝、全队列和从指定位置启动、自然完成及关机。三次成功启动各输出一条任务列表日志。

---

## 原审查条目存档

### C27. `StartQueueError`/`AutoStartError` 多套平行枚举与映射，返回值带着只给日志和测试用的字段
- **严重度：低｜修复风险：中**
- **位置**：
  - `AutoStartError` 1:1 翻译 `ConnectSubmitError`：`start_coordinator.h:27-33`、`start_coordinator.cpp:74-85`、`http_api_control.cpp:249-260`。
  - `StartQueueError` 映射写三份：`http_api_control.cpp:278-297` 与 `start_coordinator.cpp:265-288` 映射完全相同；HTTP 还在 `:223` 先 `validate_start_selection` 预规划一次，随后 `start_task_queue` 在 `task_executor.cpp:85` 对同一输入再 `plan_start_selection` 一次，并把已预检的 `NoEnabledTasks`/`IndexOutOfRange` 再写一遍分支。
  - `StartQueueResult` 携带 `AppendedTask` vector、`tasks`、`appended` 只为让 HTTP 和 Coordinator 拼两段一模一样的 `type#id` 成功日志（`http_api_control.cpp:267-276`、`start_coordinator.cpp:250-259`）；失败时的 `tasks.clear()` 也只是维护内部不变量。`tracker=nullptr`、`client_type="Official"` 默认参数仅测试在用，默认 client_type 有漏传误注风险。
- **减法方案**：把 `NotConfigured` 并入 `ConnectSubmitError`，删除 `AutoStartError` 和 `begin` 内的翻译 switch；导出纯函数 `start_queue_error_code(StartQueueError)` 供 HTTP 与 Coordinator 共用，HTTP 预检和启动结果复用同一个错误响应 lambda；选区预检只做越界/启用计数扫描、不分配指针 vector；成功日志（含任务列表）收进 `task_executor` 内打一次，返回值瘦成错误码 + 失败定位 `{index,type}`，`tracker` 改引用并删除 `client_type` 默认值。失败路径的 `appended` 断言已随 [T9](021-refactor-1-t7-t9-t10.md) 删除。
