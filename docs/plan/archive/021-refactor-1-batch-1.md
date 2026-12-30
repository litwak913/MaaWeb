# 021 重构审查 · 第一批完成与验收归档（正确性 bug 批次）

> 来源：`docs/plan/archive/021-refactor-1.md` 第五节第 1 批（含建议并入第一批的 `POST /api/shutdown` detach 线程补充项）。
> 完成日期：2026-12-29。归档文件不再随活计划追改；后续批次（第二批至第五批）继续见 `docs/plan/archive/021-refactor-1.md`。
> 各 C 项的逐条落地摘要与原审查条目已分别存于：
> - C1–C3：`docs/plan/archive/021-refactor-1-c1-c3.md`
> - C4–C6：`docs/plan/archive/021-refactor-1-c4-c6.md`
> - C9、C10、C14：`docs/plan/archive/021-refactor-1-c9-c10-c14.md`

## 批次范围与最终补充提交

| 范围 | 提交 | 状态与归档位置 |
| --- | --- | --- |
| C1、C2、C3 | `e859ffa`、`7760226`、`f540cd2` | 已修复并归档至 `021-refactor-1-c1-c3.md` |
| C4、C5、C6 | `a87a077`、`ab0fc3d`、`ca0e245` | 已修复并归档至 `021-refactor-1-c4-c6.md` |
| C9、C10、C14 | `9314369`、`12e6a5f`、`3748faa` | 已修复并归档至 `021-refactor-1-c9-c10-c14.md` |
| `/api/shutdown` detach 线程（未编号补充项） | `6de8ede` `fix(http): replace detached shutdown threads with deduplicated joinable worker` | 本次检查确认仍存在后修复：`HttpServer::Impl` 持有唯一可 join 延时 worker（`shutdown_mutex` + `shutdown_cv` + `shutdown_scheduled`/`shutdown_cancelled` 去重），80ms 等待可被条件变量唤醒取消；`/api/shutdown` 路由立即返回 202 `{"shutting_down":true}`，worker 延时后调用 `config.shutdown` 钩子（钩子改为同步直接调用 `ctx.request_shutdown()`，不再 spawn detach 线程）；`HttpServer::stop()` 与 `~Impl()` 均在锁外 `join` worker，保证捕获对象（`ShutdownSignal` 等）不先于回调销毁。新增 `test_http_server.cpp` 两个真实 HTTP 用例并登记进 CMake；同步 `001` 的 `/api/shutdown` 契约描述 |

## 最终代码检查结论

对第一批全部修复提交做了交叉复核，未发现阻断性或遗留回归：

- **C1**：主文件与 `.bak` 均在补写 `token` 前经 `check_startup_listen` 校验显式 `listen` 类型；缺失/`null` 先补 `host/port` 默认骨架再补 `token`，不残留残缺 `listen`。
- **C2**：`CoreNative` 锁序固定 `handle_mutex → mutex`（`load`/`disconnect`/析构持独占锁，`screencap` 持共享锁跨慢调用且不持 `mutex`）；HTTP 截图路径不跨 `screencap()` 持有 `runtime_mutex`（截图期间 `status` 不被拖死），截图期间发生断连后返回 `409 not_connected`。
- **C3 / C4**：跨轮 `TaskRunTracker` 清理与陈旧终态过滤、等长 XOR 常量时间比较均有对应单测覆盖并通过。
- **C5 / C6**：`CoreStub` 队列操作均在 `mutex` 内，`jobs` FIFO 消费，`reject_connect` 提交时锁存，运行中连接不提前清 `connected_`；`connected_` 在发 `AsyncCallInfo` 前写入。
- **C9 / C10 / C14**：配置纯校验先于一切断连/热更新副作用；WS 丢帧告警数量级采样且在锁外输出；慢连接关闭先关后排空且 `stop()` 锁外 `close`（有 `close_mutex` + `ws_valid` 防栈对象悬垂引用）。

## 验收记录

1. **回归测试修复前红、修复后绿**：
   - C1、C3–C6、C9 的回归测试均在各自修复提交中补齐并全绿（详见各批归档）。
   - 本次对新增的 shutdown 回归测试在修复前基线（`4c28c0d`）源码上实测复跑，如期失败（红）：
     - `POST /api/shutdown 并发重复请求…`：24 个并发请求触发 `calls` 不等于 1（旧代码每请求各起一个 detach 线程），3 条断言失败；
     - `HttpServer 析构 join 在途停机回调…`：`server.reset()` 仅耗时 `2ms` 即返回（回调仍在 150ms 睡眠中，旧 detach 线程未被收拢），`elapsed_ms >= 100` 断言失败。
   - 恢复修复后代码，`build` 与 `build-embed` 双构建均重新编译通过，`ctest --test-dir build` 与 `ctest --test-dir build-embed` 均 100% 通过。
   - **门控说明**：本次验收未设置 `MAAWEB_TEST_CORE_DIR`，Native 契约子集未运行（Stub 单测全量运行通过）；与报告末尾提醒一致，不以单一 `ctest` 绿勾冒充 Native 已验证。
2. **`/tmp` 隔离 Stub 冒烟（唯一端口 + `/tmp` 独立配置目录，跑完清理）**：
   - **C1 启动拒启/补齐**：`{"version":1,"listen":123}` 与 `"listen":"bad"` 均以退出码 `1` 结构化拒启（非旧版 SIGABRT/134）；`"listen":null` 正常启动且配置补齐默认 `host=127.0.0.1`、`port=9527` 与非空 token。
   - **C9 非法 PUT 不断连**：Stub 已连接状态下提交 `game.client_type` 改为 `Bilibili` 且 `listen.port=0` 的 `PUT /api/config`，返回 `400 config_listen_invalid`，随后 `/api/status` 中 `connected` 仍为 `true`。
   - **C2 并发截图 + 断连**：4 线程连续请求 `/api/screenshot` + 1 线程循环 `disconnect`/重连持续 3 秒（共 93 次断连、16,395 次截图请求）：截图响应仅出现 `200`（6 次）与断连窗口的 `409`（16,383 次），无 5xx 或其他异常状态，daemon 全程存活并最终退出码 0。
   - **并发重复 `/api/shutdown`**：连续 10 轮独立 daemon，每轮 16 个线程经 barrier 同时齐射 `POST /api/shutdown` 并叠加 3 个并发 WS 连接/断开抖动线程：10 轮共 160 个请求**全部收到 202 `{"shutting_down":true}`**，daemon **全部以退出码 0 退出**（单轮自齐射起至进程退出总耗时约 220ms 量级，远低于 3s 阈值）。
3. **关联 WS 冒烟（随 C10/C14 已验）**：正常 WS 客户端帧序与 Stub 任务链 `completed` 收帧正常；12 个不读数据的慢连接 + 3 线程并发 WS 连接抖动下，停机均在 `/api/shutdown` 响应后约 103ms 退出。

---

# 原“第一批”计划条目存档

1. **第一批：修已复现的正确性 bug（每项独立 commit，先补回归测试）**
   - ~~C1 配置 `listen` 崩溃、C2 截图/断连句柄 UAF、C3 Tracker 跨轮清理~~（已完成并归档至 `archive/021-refactor-1-c1-c3.md`）。
   - ~~C4 `token_equal`、C5 Stub 队列覆盖、C6 Stub `connected_` 时序~~（已完成并归档至 `archive/021-refactor-1-c4-c6.md`）；~~C9 纯校验前置、C10 WS 告警风暴、C14 WS 关闭顺序~~（已完成并归档至 `archive/021-refactor-1-c9-c10-c14.md`）。
   - 验收：新回归测试在修复前红、修复后绿；`build` 与 `build-embed` 双构建 `ctest` 通过；`/tmp` 隔离 Stub 下跑并发截图+断连、并发重复 `/api/shutdown`（对应 C 列表中的 shutdown 修复，若不在首批需先临时避免并发连发）和非法 PUT 不断连冒烟。

> 补充提醒：`POST /api/shutdown` 的 detached 80ms 线程问题（位置 `http_api_control.cpp:68-75` + `main/daemon.cpp:29,38`）在上文按严重度未单列编号，但证据充分：每次请求 spawn 一个 detach 线程睡 80ms 后调用捕获自栈上 `ShutdownSignal` 的 `std::function`，多请求叠加时后续线程可能在 daemon 快速停机、`ShutdownSignal` 析构后醒来调用（Linux 向已关闭甚至复用的 fd write，Windows 锁已析构 mutex）。它与 C11 同属中严重度、中风险修复：用 `HttpServer` 持有的一次性可 join 任务/单 worker + `atomic_flag` 去重替代无限 detach 线程，并保留“先写出 202 再触发停机”的时序。建议放入第一批一并修。
