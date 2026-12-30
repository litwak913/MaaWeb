# 021 重构审查 · 已完成项归档（C4–C6）

> 来源：`docs/plan/archive/021-refactor-1.md`（`webui` 重构审查报告）。
> 完成日期：2026-12-29。三项均已修复、补回归测试并独立提交，`ctest` 全量通过。
> 归档文件不再随活计划追改；C1–C3 见 `docs/plan/archive/021-refactor-1-c1-c3.md`，未完成的 C7+ / T* / D* 项继续见 `docs/plan/archive/021-refactor-1.md`。

## 完成记录

| 编号 | 提交 | 落地摘要 |
| --- | --- | --- |
| C4 | `a87a077` `fix(http): compare token lengths before constant-time diff (C4)` | `token_equal` 抽到 `webui/include/http/token_equal.h`（inline）：开头 `given.size() != expected.size()` 直接返回 false，再按等长累计 XOR diff，删除 `min` 长度与 `unsigned char` 长度差；新增 `test_token_equal.cpp` 覆盖等值、同长异值、长度差 256/512 倍数前缀串等回归用例 |
| C5 | `ab0fc3d` `fix(core): queue CoreStub jobs and report rejected running connect via callback (C5)` | `CoreStub` 用 `std::deque<Job> jobs` 替换单槽 `pending_job + has_job`，worker 按 FIFO 串行消费，`start()` 同样入队，已受理的 `async_connect` 不再静默丢请求；运行中（提交时 `running_`）的连接在 `Job` 锁存 `reject_connect`，轮到时异步回 `AsyncCallInfo(ret=false)` 且不改连接态（对齐 Native `ctrl_connect` 的 `!m_thread_idle` 拒绝语义）；`replay_connect` 开始时锁内清 `connected_`；`test_core_adapter.cpp` 补连续 21 次提交全回收（顺序与 call_id 精确匹配）及运行中连接回 `ret=false` 用例 |
| C6 | `ca0e245` `fix(core): update CoreStub connected state before AsyncCallInfo callback (C6)` | `replay_connect` 把 `connected_ = !fail` 的锁内赋值移到 `emit(AsyncCallInfo)` 之前（发事件仍不持锁），消除自动启动读到 `not_connected` 的假失败竞态；新增在 `AsyncCallInfo` 回调内同步查询 `connected()` 的确定性回归测试（成功即 true、失败即 false），成功契约断言去掉 `eventually_true` 轮询；未改动 `running_ = false` 的收敛时机 |

---

# 原审查条目存档

### C4. `token_equal` 用 `unsigned char` 截断长度差，不等 token 被判相等
- **严重度：中｜修复风险：低**
- **位置**：`webui/src/http/http_server.cpp:60-71`。
- **证据**：长度差为 256 的倍数时 `(unsigned char)(given.size() ^ expected.size())` 变成 0，循环只比短串长度，因此 `token + 256 字节填充` 返回 true（已实测 HTTP 200）。
- **影响边界**：**不是免密绕过**，攻击者仍须先知道完整 token 前缀；但明确违背“精确 token 匹配”与函数名语义。
- **减法方案**：开头 `if (given.size() != expected.size()) return false;`，随后按 `given.size()` 固定长度累计 XOR diff，删除 `min` 计算。

### C5. `CoreStub` 用单槽 `pending_job` 模拟异步队列，快速重连直接丢任务
- **严重度：中｜修复风险：低**
- **位置**：`webui/src/core/core_stub.cpp:548-567`、`:616-629`（及成员 `pending_job` / `has_job`）。
- **证据**：每次 `async_connect` 覆盖 `pending_job`，已受理返回 `call_id>0` 的请求可能永远没有 `AsyncCallInfo`。HTTP 又允许空闲态重复 connect，前端按 `call_id` 等结果会挂到超时。最小程序实测连续提交 21 次仅回 1 次。
- **减法方案**：用 `std::deque<Job> jobs` 替换 `pending_job + has_job` 两个字段，worker 每次从队首取一个任务。同步明确“运行中调用 `async_connect`”的行为并与 Native 对齐（Native 入队后异步回 `ret=false`，不是静默丢请求）。

### C6. `CoreStub` 先发 `AsyncCallInfo(ret=true)` 再写 `connected_`，自动启动可误报 `not_connected`
- **严重度：中｜修复风险：低**
- **位置**：`webui/src/core/core_stub.cpp:410-422`；竞态触发链 `webui/src/tasks/start_coordinator.cpp:234-249` → `webui/src/tasks/task_executor.cpp:81-83`。
- **证据**：Stub `emit(AsyncCallInfo)` 入队后立即可能被 drain 线程消费并唤醒自动启动 worker，而回放线程尚未执行 `connected_ = true`，导致 `start_task_queue` 查到 `!connected()` 并发布虚假的 `start_failed`。
- **减法方案**：把 `connected_ = !fail` 的锁内赋值移到 `emit(AsyncCallInfo)` 之前，发事件时仍不持锁（与 Native 回调前已连接的事实一致）。
- **重要反例提醒**：**不要**为消除测试轮询而把 `running_ = false` 也挪到 `AllTasksCompleted` 之前——Native/core 本身也是在终态回调后才让 `running` 翻 false，提前改反而会放大 C3 的跨轮窗口。`running()` 的异步等待测试是合理的。
