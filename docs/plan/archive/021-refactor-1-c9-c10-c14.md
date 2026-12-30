# 021 重构审查 · 已完成项归档（C9、C10、C14）

> 来源：`docs/plan/archive/021-refactor-1.md`（`webui` 重构审查报告）。
> 完成日期：2026-12-29。三项均已修复并独立提交，`build` 与 `build-embed` 下 `ctest` 均通过，并完成隔离 Stub daemon 冒烟验证。
> 归档文件不再随活计划追改；C1–C3、C4–C6 见 `docs/plan/archive/021-refactor-1-c1-c3.md`、`docs/plan/archive/021-refactor-1-c4-c6.md`，未完成的 C7+ / T* / D* 项继续见 `docs/plan/archive/021-refactor-1.md`。

## 完成记录

| 编号 | 提交 | 落地摘要 |
| --- | --- | --- |
| C9 | `9314369` `fix(http): validate full config before side effects in PUT /api/config (C9)` | 新增 `config::validate_config(const json&) -> ApplyResult` 统一完整纯校验（object → version → listen → token → game → task_queue），吸收并删除仅校验一半的 `validate_game_block`，统一非数组 `task_queue`（`400 invalid_task_queue`）与条目错误（`400 invalid_task_entry {index,field,reason}`）拒绝规则；`PUT /api/config` 在一切断连/热更新前调用，`ConfigStore::apply` 复用同一校验；HTTP 在纯校验通过后保留原 `task_queue` 规范化供运行中比对与落盘。`test_config.cpp` 补 `validate_config`/`apply` 一致性、错误码顺序及内存不变用例；隔离 Stub 冒烟确认已连接状态下修改 `client_type` + 非法 `listen.port` 返回 400 `config_listen_invalid` 且 `connected` 保持 `true`；同步 `001` 契约说明 |
| C10 | `12e6a5f` `fix(http): sample WS drop warnings and log outside session locks (C10)` | `broadcast_event` 丢帧告警改为数量级采样（`should_log_drop_count`：累计 1、10、100、1000… 才告警），丢帧采样与慢连接关闭告警均先收集到局部 `PendingWarning` 列表、释放 `sessions_mutex` 与 `session->mutex` 后再输出 `spdlog::warn`，切断慢连接“丢帧→锁内日志 I/O→drain 变慢→更多丢帧”正反馈；淘汰顺序、`close_requested` 与队列上限未改动；通过正常 WS 客户端帧序与任务链完成冒烟 |
| C14 | `3748faa` `fix(http): close slow WS before draining and close sockets outside session lock (C14)` | `handle_ws` 每轮 `ws.read` 后先查 `close_requested`：命中即直接 `ws.close()` 退出，不再向慢连接排空 256 条积压帧、也不再对已关闭 socket 收尾 `drain`；正常活跃 WS 帧序不变。`stop()` 在 `sessions_mutex` 内只拷贝 `shared_ptr<WsSession>` 列表与计数，释放锁后逐个调用 `ws.close()`；为保证锁外 close 安全，`WsSession` 增加 `close_mutex` + `ws_valid`（`handle_ws` 退出时在 `close_mutex` 下先 `unregister_session` 再置 `ws_valid=false`），消除快照后 handler 退出析构栈上 `WebSocket` 导致的悬垂引用。冒烟：12 个不读数据的慢连接 + 3 线程并发 WS 连接/断开抖动下连续 3 轮停机，daemon 均在 `/api/shutdown` 响应后 ~103ms 退出 |

---

# 原审查条目存档

### C9. `PUT /api/config` 在完整配置校验与写盘前执行断连/热更新副作用
- **严重度：中｜修复风险：低（仅前置纯校验部分）**
- **位置**：`webui/src/http/http_api_config.cpp:34-108`；`webui/src/config/config_store.cpp:212-238`、`:518-570`。
- **证据**：HTTP 预检只调 `validate_game_block` 和手写队列检查；`validate_game_block` 对非 object 还返回 `ok=true`，且与 `apply` 内部重复调用。真正的 `version`/`listen`/`token` 校验直到 `:103` 才运行，而 `disconnect()` 在 `:73` 已经发生——开头的实测 `400` 断连即由此产生。
- **减法方案**：把 `apply` 的完整校验抽成 `config::validate_config(const json&) -> ApplyResult`（吸收 `validate_game_block`，不再导出半个校验器；顺带统一非数组 `task_queue` 拒绝规则）。HTTP 在一切 `disconnect` / 热更新前调用它，`apply` 复用它。保持现有校验顺序以免多错误字段请求的首个错误码漂移。
- **逻辑说明**：所有原本会被 `apply` 拒绝的请求，行为严格变为“无副作用拒绝”。写盘失败后的补偿见 C11。

### C10. WS 队列每丢一帧就在双锁内 `spdlog::warn`，慢连接形成正反馈日志风暴
- **严重度：中｜修复风险：低**
- **位置**：`webui/src/http/http_server.cpp:646-664`。
- **证据**：`broadcast_event` 在 bus drain 线程同步执行，持 `sessions_mutex` 和 `session->mutex` 写 stdout + 文件日志。慢连接丢帧越多→日志 I/O 越多→drain 越慢→所有 WS 会话队列更容易满。相邻的关闭告警已经有 `!was_closing` 边沿触发，丢帧告警却没有。
- **减法方案**：改为边沿或数量级采样（如 1、100、1000…）记录，并先收集告警、释放锁后再输出；淘汰顺序、`close_requested` 和队列上限完全不动。

### C14. WS 关闭顺序与背压目标相反，且停机时在全局会话锁内阻塞 `ws.close()`
- **严重度：中｜修复风险：中**
- **位置**：`webui/src/http/http_server.cpp:532-586`、`:623-638`。
- **证据**：
  - `handle_ws` 每轮先 `drain(*session)`，之后检查 `close_requested`。慢连接因状态帧积压 256 条被判关闭后，还要先尝试把积压逐条发给这个慢连接（单帧写超时上限 10s）才走到 `ws.close()`；关闭后又执行一次 `drain`（`:583`）。
  - `HttpServer::stop` 持 `sessions_mutex` 逐个调用可能阻塞数秒的 `ws.close()`，而同锁保护的其他会话注册/注销被一并拖住。
- **减法方案**：循环内先检查 `close_requested` 再决定是否 `drain`，主动关闭后直接退出且不再对 closed socket 收尾 `drain`；`stop()` 在锁内只拷贝 `shared_ptr<WsSession>` 列表，锁外逐个 close。
- **逻辑说明**：只改变已判定慢连接/已关闭连接的清理时序，正常活跃 WS 的帧序不变；需用慢读客户端冒烟确认停机时间缩短。
