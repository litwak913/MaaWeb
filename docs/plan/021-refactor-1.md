# `webui` 重构审查报告（`remove-shit` 只读分析）

本次未修改仓库文件，`git status` 干净。审查覆盖 `webui` 自有代码、测试、CMake 与相关文档，并交叉核对了 `entry`、前端消费点和上游 MaaCore 行为。

## 验证基线与实测证据

- `build` 与 `build-embed` 下 `ctest` 均通过：100 个 doctest 用例、1270 条断言。
- 但 Native 契约测试**并未执行**：未设置 `MAAWEB_TEST_CORE_DIR` 时，测试函数直接 `return`，doctest 仍报告 `0 skipped`，`ctest` 报告 100% passed。
- 在 `/tmp/opencode` 隔离运行 daemon 与最小验证程序，复现了以下问题（临时文件已清理）：
  1. 连接状态下 `PUT /api/config` 同时修改 `game.client_type` 并传入非法 `listen.port`：接口返回 `400 config_listen_invalid`，但 `status.connected` 已从 `true` 变成 `false`。
  2. 启动配置文件写入 `{"version":1,"listen":123}`：daemon 抛出未捕获的 `nlohmann::json type_error.305`，退出码 `134`（SIGABRT）。
  3. 非回环来源请求中，真实 token 为 `abc` 时，携带 `abc + 256 个 'x'` 的 Bearer token 返回 `200`，错误短 token 返回 `401`。
  4. `POST /api/connect` 传入 `"touch_mode":123` 或 `"address":"   "` 均返回 `202`。
  5. 直接向 `CoreStub` 快速连续提交 21 次 `async_connect`，最终只收到 1 条 `AsyncCallInfo`。

下面各类内部均按**严重程度优先、同级修复风险从低到高**排序。修复风险指实施与回归风险，不是改动行数。

---

# 一、代码问题清单

> 原高严重度项 C1–C3 已于 2026-12-29 修复并归档至 `docs/plan/archive/021-refactor-1-c1-c3.md`（上文实测证据保留审查当时基线）；下文编号保留原报告序号以便交叉引用。

---

## 中严重程度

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

### C7. `EventBus` 只给 listener 兜异常，normalizer / 广播 / 落盘异常会直接终止进程
- **严重度：中｜修复风险：低**
- **位置**：`webui/src/bus/event_bus.cpp:48-116`、`:118-163`、`:212-220`。
- **证据**：`listener` 有单独 `try/catch`，而 `normalizer(raw)`、`broadcast`、`events_log->info` 都在 drain `std::thread` 内裸奔，任何异常逃逸即 `std::terminate`。另外公开测试缝 `drain_once()` 若在 `start()` 后调用，会与 drain 线程并发跑 `process`，破坏 `EventNormalizer` 单线程假设。
- **减法方案**：在 `process()` 外包一层统一异常日志兜底（listener 内层兜底可保留以保证后续 listener 不受影响）；结合 T8 删除测试专用的 `drain_once` 和未 `start()` 分支后，顺带消除误用面。

### C8. `FieldKind::Json` 对声明字段写死 `type_ok = true`，必填数组可被 `null` 绕过
- **严重度：中｜修复风险：低**
- **位置**：`webui/src/tasks/task_registry.cpp:152-153`、`:277-330`。
- **证据**：`Recruit.select/confirm` 标了 `required=true` 且默认值为数组，但 `FieldKind::Json` 分支不校验类型，因此 `select:null`、`confirm:"x"` 能通过 400 前校验，直到 `append_task` 才变成 `502` 或热更 `409`。同类还有 `Fight.drops` 等共 7 个字段。
- **减法方案**：保持 wire 上的 `"kind":"json"` 不变，按现有 `field.default_value` 容器类型校验 `value.is_array()` 或 `value.is_object()`，无需新增字段 schema。顺手把上方单独处理的 Enum 并入 switch，删除不可达的 `case Enum` 和恒初值 `type_ok`。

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

### C11. 运行中热更新非原子：部分下发失败或落盘失败会留下“core 已改、配置没改”
- **严重度：中｜修复风险：中**
- **位置**：`webui/src/tasks/queue_control.cpp:44-91`；`webui/src/http/http_api_tasks.cpp:83-93`、`:146-176`；`webui/src/http/http_api_config.cpp:85-104`。
- **证据**：批量循环前 k-1 条 `set_task_params` 成功后第 k 条被拒，接口返回整体 `409` 且不写盘，但前几条在 core 里已生效；单条和批量路径在 core 下发成功后若写盘失败（500），同样留下运行态与配置漂移。现有测试对这块纯逻辑零直接覆盖（见 T3）。
- **减法方案**：先决策失败语义，推荐保持 001 的“失败不落盘”，用最小补偿而非事务状态机：下发前在局部保存已成功项的旧 `live_params` 快照，后续条目失败或写盘失败时逆序回滚并记录回滚失败日志。落盘/回滚错误详情只进日志。
- **逻辑说明**：改变的是原本静默半生效的失败路径；不要把顺序简单反过来（先写盘后推 core），否则只是把不一致换到 core 拒绝场景。

### C12. `/api/connect` 与自动连接各写一套字段解析，同一参数两种结果
- **严重度：中｜修复风险：中**
- **位置**：`webui/src/http/http_api_control.cpp:95-137`；`webui/src/tasks/connect_request.cpp:14-40`、`:44-111`；`webui/include/tasks/connect_request.h:23`。
- **证据**：
  - HTTP 不 trim `adb_path/address`（纯空格地址实测返回 202）；配置路径 trim 并拒绝空白。
  - `touch_mode`/`config` 非字符串在 HTTP 被静默当缺省（实测 202），字符串非法值却 400。
  - `"extras":null` 在 HTTP 被赋给 `optional<json>` 后判为非对象报 400，配置路径却忽略 null；空对象 `{}` 在 HTTP 会调 `set_connection_extras`，配置路径却跳过。
  - `submit_connect_request` 内 `!extras->is_object()` 与 Adapter 层已有的对象校验重复。
- **减法方案**：删除 `submit_connect_request` 中重复的 `is_object()`；提取一个 JSON→`ConnectRequest` 的共用字段归一化函数，两条入口共用 trim/默认值/extras 规则，HTTP 只映射自身错误码。
- **逻辑说明**：统一后非法/边界请求的响应会变化（属修正不一致）。实施前确认两点口径并同步 001：① `extras:null` 按缺席还是 400（建议缺席，`{}` 也不调用 extras）；② 非字符串 `touch_mode/config` 是否严格 400（建议 400）。

### C13. `StartCoordinator` 先提交连接再置 pending，逼出一套全局结果缓存和淘汰补丁
- **严重度：中｜修复风险：中**
- **位置**：`webui/src/tasks/start_coordinator.cpp:61-97`、`:99-125`、`:151-225`；`webui/include/tasks/start_coordinator.h:77-110`。
- **证据**：
  - `begin` 在 `:75` 已 `submit_connect_request`，直到 `:87` 才加锁写 `pending_`/`pending_call_id_`。
  - 为接住这段窗口内早到的结果，`on_event` 把**所有** `what=="Connect"` 的结果（包括手动 connect）塞进 `results_` map + `result_order_` deque，满 8 条淘汰。若 pending 结果尚未被 worker 取走就被后续 8 个无关 Connect 结果挤出，`cv_.wait` 条件永不成立，`starting` 永久卡住。
  - `ConnectResult.why` 入缓存时恒为 `{}`，导致 `:217 if (result.why.empty())` 恒真；`cancel_pending`/`clear_pending_locked` 中的 `notify_all()` 对当前 wait 谓词无效；`clear_pending_locked` 名字带 `_locked` 却自己加锁。
- **减法方案**：把非阻塞的 `submit_connect_request` 与 `pending_`/`pending_call_id_` 的发布放在同一个 `state_mutex_` 临界区（回调经 EventBus 异步投递，drain 线程只短暂等这把锁，无锁反转），直接只保存匹配 `pending_call_id_` 的单个 `std::optional<bool> pending_result_`。删除 `results_`、`result_order_`、`ConnectResult`、8 条淘汰和无效 `notify_all()`，`_locked` 函数改名。锁序仍保持 `state_mutex_` 释放后再取 `runtime_mutex_`。

### C14. WS 关闭顺序与背压目标相反，且停机时在全局会话锁内阻塞 `ws.close()`
- **严重度：中｜修复风险：中**
- **位置**：`webui/src/http/http_server.cpp:532-586`、`:623-638`。
- **证据**：
  - `handle_ws` 每轮先 `drain(*session)`，之后检查 `close_requested`。慢连接因状态帧积压 256 条被判关闭后，还要先尝试把积压逐条发给这个慢连接（单帧写超时上限 10s）才走到 `ws.close()`；关闭后又执行一次 `drain`（`:583`）。
  - `HttpServer::stop` 持 `sessions_mutex` 逐个调用可能阻塞数秒的 `ws.close()`，而同锁保护的其他会话注册/注销被一并拖住。
- **减法方案**：循环内先检查 `close_requested` 再决定是否 `drain`，主动关闭后直接退出且不再对 closed socket 收尾 `drain`；`stop()` 在锁内只拷贝 `shared_ptr<WsSession>` 列表，锁外逐个 close。
- **逻辑说明**：只改变已判定慢连接/已关闭连接的清理时序，正常活跃 WS 的帧序不变；需用慢读客户端冒烟确认停机时间缩短。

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

### C16. `HttpServer` 14 个可选钩子是早期“冻结占位契约”遗留，路由表大面积机械复制
- **严重度：中｜修复风险：低**
- **位置**：`webui/include/http/http_server.h:24-80`；`webui/src/http/http_server.cpp:36-51`、`:243-417`；`webui/src/http/http_api_resources.cpp:8-13`。
- **证据**：
  - 生产 `DaemonApp` 总是注入全部 14 个业务钩子，`webui/tests` 没有任何地方实例化 `HttpServer`；但每条路由都保留 `!config.x → 501` 分支，`get_status` 还保留一份永不触发的伪 200 响应（`core_mode:"none"`，且漏了契约字段 `active_tasks`）。
  - 14 段包装 lambda 几乎逐行重复，其中 12 段把 Content-Type 写死为 `"application/json"`，无视 `ConfigReply::content_type`。
  - `ConfigReply` 名字停留在 M1；`http_server.cpp` 的 `set_json_error` 与 `http_reply.cpp` 的 `error_reply` 重复拼同一错误 JSON；`bind_resources_api` 整文件只为给单个 lambda 赋值。
  - `http_server.h:93` 注释说 `start()`“重复调用不做保护”，实现 `:604` 明明有 `running.exchange` 保护。
- **减法方案**：加文件内 `respond(res, reply)` 统一写 `status/body/reply.content_type` 和一个小型钩子路由注册助手；`ConfigReply` 改名 `ApiReply`，14 个钩子统一返回类型。删除业务路由上的未注入分支与伪 `get_status`（保留 `/api/copilot`、`/api/copilot/upload` 两个真实未实现端点的 501）。若想进一步消掉 `std::function` 成员表，可改成单个路由安装回调，但用本地泛型 helper 已足够减法。同步删 `bind_resources_api` 或保留直接注册，不维持空壳分层。
- **验证**：仓库内没有 `HttpServer` 裸实例测试依赖这些分支；改后做一轮 curl 冒烟即可。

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

### C18. `bus` 与 `tasks` 双向耦合，`EventNormalizer` 名义纯转换、实则暗改 tracker
- **严重度：中｜修复风险：中**
- **位置**：`webui/include/bus/event_normalizer.h:12-14,51-61`；`webui/include/tasks/task_run_tracker.h:12-14,34`；`webui/src/bus/event_normalizer.cpp:3,375,433`；`webui/src/tasks/task_run_tracker.cpp:3`；对照 `docs/plan/001-architecture.md:54`“bus 不感知 tasks”。
- **证据**：`EventNormalizer` 直接持有并调用 `tasks::TaskRunTracker&`，而 `TaskRunTracker::observe` 又接收 `bus::Event&`，模块级形成 `bus ↔ tasks` 环；tracker 的状态迁移藏在 normalizer 的不同分支里，读者不逐行看实现不知道哪些事件会改 tracker。
- **减法方案**：
  - `TaskRunTracker::observe` 改收 `(std::string_view type, nlohmann::json& payload)`，移除 `tasks → bus` 头依赖；`Event` 留在 `bus` 基础事件类型头中。
  - `EventNormalizer` 不直接绑具体 `TaskRunTracker` 类型，改由 `app` 注入一个观察回调（或在总线前处理管线里显式串接 `normalize` 与 `tracker.observe`），让依赖单向化、副作用显式化。若暂不做此代码重构，`001:54` 必须先按现状如实改写，不能再声称单向。

### C19. 共享库导出与测试链接模型跨平台不一致，测试目标无条件污染发布构建
- **严重度：中｜修复风险：中**
- **位置**：`webui/include/main/export.h`；`webui/CMakeLists.txt:40-44`、`:61-62`；`webui/src/resources/recruit_tag_catalog.h:39,48,53`；`webui/tests/CMakeLists.txt:15-23`。
- **证据**：
  - `entry` 在 Windows 只需 5 个导出符号（`run_daemon`、`executable_path`、`resolve_shell_target`、`probe_daemon`、`request_daemon_shutdown`），但测试直接链接 `MaaWebUI` 共享库并调用 `ConfigStore`、`StartCoordinator`、`WsFrameQueue` 等**未标导出宏**的类。Linux 因默认全符号可见掩盖了问题；MSVC 下默认构建（含 tests）大概率链接失败（静态推断，未在 Windows 实测）。
  - `RecruitTagCatalog` 单独被加上 `MAAWEB_UI_API` 暴露出“为了让测试链接，逐个往内部类贴导出宏”的补丁模式，而它根本不是 `entry` 的外部依赖。
  - Linux 下未设 hidden visibility，连 `libMaaWebUI.so` 内部静态链接的 Brotli 等符号也全部外泄到动态符号表。
  - `find_package(doctest)` 和 `add_subdirectory(tests)` 无条件执行，`MAAWEB_EMBED_FRONT=ON` 发布构建也强制编译测试。
- **减法方案**：把内部实现放进 PIC 的内部 STATIC/OBJECT 库，`MaaWebUI` 只导出 `entry` 需要的共享库入口；`maaweb-tests` 链接内部实现目标，测试消费类不再贴 `MAAWEB_UI_API`。CMake 引入 `include(CTest)` / `BUILD_TESTING` 开关（默认 ON 保持现有开发体验）。**不要只开 `-fvisibility=hidden`**，必须先处理测试链接目标。

---

## 低严重程度

### C20. `EventNormalizer` 用 29 连字符串 `if` 代替静态表，msg 分派写两遍，且有重复深拷贝与清理漏网
- **严重度：低｜修复风险：低**
- **位置**：`webui/src/bus/event_normalizer.cpp:44-73`、`:110-217`、`:343-356`、`:364-435`、`:497-512`、`:522,561`；`webui/src/tasks/task_run_tracker.cpp:210-239`。
- **证据与减法**：
  - `classify_extra` 约 90 行里 28 项只是固定 `what → {kind, level}`，改成静态数组/哈希表 + 6~8 行查找，仅 `RecruitResult` 的 `level>=5` 保留一段特判，净删约 70–80 行。
  - `mapped_msg` 13 项和后面 `switch(msg)` 13 项完全重复，删掉不可达的 `default` 分支路径。用一张 `AsstMsg → Category` 表先查类别（未命中直接 `Unmapped`，**再 parse JSON**），既消一次 switch 又严格保留“未映射 msg 即使带坏 JSON 也记 `unmapped` 而非 `invalid`”的现行契约。
  - `details_object` 返回 `const json&`（缺失返回函数内 static 空对象），消掉多处整棵 `details` 深拷贝（如 `:522` 与 `:561` 的两次拷贝）。
  - `TaskChainExtraInfo` 过滤信封字段时把上游自动注入的 `uuid` 一并排除；`switch_theme_targets_` 在收到无 `taskid` 的 `{}` `TaskChainStopped`（此时 `erase(0)` 擦不到真实 id）或 `AllTasksCompleted` 时清空兜底。
  - `TaskRunTracker` 删掉重复三次的 `int_or_zero`、同条件重复的 `payload.value("task_chain",...).empty()`、两个分支完全相同的 `update_active_status`，以及算完写进 `chain.status` 后马上 `chains_.clear()` 根本无人读的 `keep_completed` 死计算。

### C21. `ConfigStore` 写盘错误码被清理动作覆盖，0600 权限设置时机过晚，`.bak` 恢复逻辑复制两份
- **严重度：低｜修复风险：低**
- **位置**：`webui/src/config/config_store.cpp:290-325`、`:347-358`、`:375-423`、`:454-494`。
- **证据与减法**：
  - `rename(tmp,file,ec)` 失败后 `remove(tmp,ec)` 成功会把 `ec` 清成 0，最终报 `"原子替换失败: Success"`（`:416-420`）。先保存 `rename_ec` 或用独立 `rm_ec`。
  - 含 token 的 `.tmp` 先按默认 umask（常是 0644）写完全文再 `chmod 0600`（`:389-413`），同机其他用户存在读取窗口；打开文件后、写内容前设置权限即可。
  - `Impl::read_document` 是一行透传包装，内联删除。
  - `read_config_readonly` 与 `load_and_init` 复制了约 35 行主文件/`.bak` 解析与错误拼接。抽一个内部纯读取函数共用，但必须保留“主文件 JSON 合法而 version 不支持时**不采纳 `.bak`**”这一特殊分支与现有日志语义。

### C22. `RecruitTagCatalog` 同一文件解析两遍，多层重复兜底和只为假想场景存在的缓存分支
- **严重度：低｜修复风险：低**
- **位置**：`webui/src/resources/recruit_tag_catalog.cpp:39-75`、`:96-113`、`:129-189`、`:219-248`。
- **证据与减法**：
  - Official/Bilibili 时客户端词条文件与 `kLabelSources[0]` 是同一个 `recruitment.json`，却解析两遍；直接复用解析结果（顺带动 `TagTable` 只为 label 表构建从未读取的 `entries` vector）。
  - `cache.size() >= 8` 清缓存以 `client_type` 为键，而生产 provider 只会返回 6 个合法客户端之一，正常最多 6 个键；删掉该伪容量管理，并明确 provider 返回合法 `client_type` 的前置约定。空 provider 现在还会拿 `""` 去拼 `global//resource/...` 读盘，改为开头直接返回 `unavailable`。
  - 内层 `parse_tags_file` 已包 `try/catch` 且 parse 用了 `allow_exceptions=false`、字段都判了 `is_string()`，外层又包一层；`is_directory` 预检、`has_tags_object` 内层判空、`is_regular_file || ec` 都有冗余分支。保留一层异常边界和真实判空即可。

### C23. `CoreNative` / `core_paths` 有一批只服务旧注释或未读字段的结构
- **严重度：低｜修复风险：低**
- **位置**：`webui/include/core/core_native.h:10-17,27-30`；`webui/src/core/core_native.cpp:190-261,407-412,428-430`；`webui/include/core/core_paths.h:16`；`webui/src/core/core_paths.cpp:12-77`。
- **证据与减法**：
  - `core_native.h:10-11` 声称 6 个 `kLoadCode*` 供“daemon 分派、契约测试断言”，实际 daemon 只按 `core_dir_explicit` 分派，测试从不读它们；它们只在 cpp 内被转成 `std::string` 放进 `CoreLoadResult.code` 再打日志。删除 6 个多余常量、直接保留契约要求的 code 字面量，或改为测试真正断言 `code`（二选一，别维持假注释）。
  - `CoreDirProbe.missing` 生产无人读取，只服务测试里 `missing.size()` 断言，而同一内容已拼进 `detail` 又重复打日志；删字段，测试改验 `detail` 中的关键缺失项。
  - `find_core_lib` 三个平台分支各造一个只有 1 个元素的数组再 range-for；直接定义单个 `kCoreLibName` 后做一次 `is_regular_file`（函数缩到约 8 行）。
  - `load` 内 10 处带 `elapsed_ms()` 的 debug 进度日志信息密度低，失败原因最终又在调用方重打；保留装载开始/完成和失败日志即可。`append_task`/`set_task_params` 共用 `normalize_params_object`（见 C17），去掉一次性局部 lambda 和重复三元。
  - 重写 `core_native.h:27-30`“核内调用不持锁做耗时事”的失实线程模型注释（`load`、`disconnect` 都持锁）。

### C24. 已规范化队列上的“非布尔 enabled 视为 true”与派生字段重复拷贝
- **严重度：低｜修复风险：低**
- **位置**：`webui/src/tasks/task_queue.cpp:131-158`、`webui/src/tasks/task_executor.cpp:26,34-42,100-104`、`webui/src/tasks/queue_control.cpp:56-65`、`webui/src/tasks/task_registry.cpp:369-407`；`SwitchTheme` 默认值在 `task_queue.cpp:82-91`。
- **证据与减法**：
  - `enabled_it == end || !is_boolean() || get<bool>()` 在同一语义下复制三份，且非法非布尔值会被悄悄当成启用。按规范化契约直接 `.at("enabled").get<bool>()`、`.at("params")`，`same_queue_structure` 用 `value("name", std::string{})` 可删掉一半迭代器查找和 `entry_name` 辅助。
  - `with_derived_task_params(type, json params, ...)` 调用方传参时拷一次、按值参数又拷一次，且非 object 重置 `{}` 掩盖上游错误。改为 `void apply_derived_task_params(type, json& params, client_type)` 原地覆盖写（覆盖写已足够，不必先 strip），`strip`/`apply` 共用规则判断。`server_for_client_type` 收入匿名命名空间，删掉只为它准备的 `"unknown" → "CN"` 防御测试。
  - `SwitchTheme.themes` 的默认值已经存在 descriptor 的 `default_value` 里，却又在通用队列规范化器里按类型字符串硬编码补一次，且放在参数校验之后（依赖 `required=false` 才碰巧生效）。移到 `task_registry` 的参数规范化小步骤并在校验前执行，保持“只补这一项默认、不注入其他字段”的契约。

### C25. 一批可直接删的死字段、单次包装与重复声明（适合一个小 commit）
- **严重度：低｜修复风险：低**
- **清单与位置**：
  - `WsFrameQueue::empty()` 全仓零调用；构造默认参数 `limit=256` 无人省略使用且与 `http_server.cpp:29` 重复，`limit==0?1:limit` 钳制也无真实输入来源（`ws_frame_queue.h/.cpp`）。删 `empty()`、默认参数和零值钳制。
  - `DaemonProbeResult::status` 只写不读；`ShellTarget::base_url` 生产只在内部拼 `window_url`，改成局部变量；`webui_version/core_mode` 若生产诊断不读可一并收窄（`main/shell_target.h/.cpp`）。
  - `http_server.cpp` 的 `make_ws_frame`、`read_file` 各只调用一次，内联（`read_file` 保留非空语义）；`heartbeat.cpp` 的 `now_epoch_ms` 单次包装可内联。
  - `task_registry.h` 的 `field_kind_name` 只在同 cpp 内使用，移入匿名命名空间并从公开头删掉；`find_task_type` 的 `type.empty()` 特判冗余（表内无空串）。
  - 重复声明/include：`connect_request.h:3,10-12` 已 include 又前向声明 `MaaCoreAdapter`；`http_api_tasks.cpp:6,8` 重复 include `task_registry.h`。
  - `DaemonContext` 使用不一致：`http_api_control.cpp:22-23` 与 `http_api_tasks.cpp:18-20` 写 `ctx_ref` 形参再立即拷成 `ctx`；四个 `bind_*_api` 统一按值接收轻量视图（内部本来就是引用成员），shutdown lambda 只捕获用到的 `request_shutdown`。
  - `DaemonApp` 里 `core_mode` 字符串引用与 `core_adapter` 双源同步维护，全生产只有一处读取；可改成由已发布 adapter 或启动期固定值推导，删 `std::string&` 成员。

### C26. `signals` 与 `logging` 的小型错误处理与死锁块
- **严重度：低｜修复风险：低**
- **位置**：`webui/src/main/signals.cpp:18-74`、`:81-133`；`webui/src/main/logging.cpp:31-45,68-98`。
- **证据与减法**：
  - `signals`：`pipe2`/`fcntl` 不检查返回值，管道创建失败时 `wait()` 的 `read(-1)` 立即失败，按“宁可误停”分支让 daemon 装配完成后立刻退出并返回 0。`pipe2` 失败状态应让 `install_shutdown_handler` 返回 false，走已有拒启出口。
  - `ShutdownSignal` 析构只 close fd，不恢复 `SIG_DFL`/注销 Windows handler、不清全局 `g_shutdown`；栈对象析构后到进程退出前来信号存在 UAF 窗口。先注销 handler、再置空指针、最后 close fd；`install_shutdown_handler` 部分注册失败也应回滚。
  - Windows `request()` 中 `{ const lock_guard lock(mutex_); }` 空块锁完立即释放，纯摆设，删。
  - `logging`：`fs::is_directory`（`:42`）与 `if (ec || !fs::is_directory(debug_dir))`（`:95`）使用抛异常重载且在 `try` 外，权限/ENAMETOOLONG 会绕过“返回 false/nullptr”的契约；改用已存在的 `error_code ec`。删掉第二个手抄 `level_name` switch，直接用 `spdlog::level::to_string_view`（核实输出字面量为 `"error"`）。

### C27. `StartQueueError`/`AutoStartError` 多套平行枚举与映射，返回值带着只给日志和测试用的字段
- **严重度：低｜修复风险：中**
- **位置**：
  - `AutoStartError` 1:1 翻译 `ConnectSubmitError`：`start_coordinator.h:27-33`、`start_coordinator.cpp:74-85`、`http_api_control.cpp:249-260`。
  - `StartQueueError` 映射写三份：`http_api_control.cpp:278-297` 与 `start_coordinator.cpp:265-288` 映射完全相同；HTTP 还在 `:223` 先 `validate_start_selection` 预规划一次，随后 `start_task_queue` 在 `task_executor.cpp:85` 对同一输入再 `plan_start_selection` 一次，并把已预检的 `NoEnabledTasks`/`IndexOutOfRange` 再写一遍分支。
  - `StartQueueResult` 携带 `AppendedTask` vector、`tasks`、`appended` 只为让 HTTP 和 Coordinator 拼两段一模一样的 `type#id` 成功日志（`http_api_control.cpp:267-276`、`start_coordinator.cpp:250-259`）；失败时的 `tasks.clear()` 也只是维护内部不变量。`tracker=nullptr`、`client_type="Official"` 默认参数仅测试在用，默认 client_type 有漏传误注风险。
- **减法方案**：把 `NotConfigured` 并入 `ConnectSubmitError`，删除 `AutoStartError` 和 `begin` 内的翻译 switch；导出纯函数 `start_queue_error_code(StartQueueError)` 供 HTTP 与 Coordinator 共用，HTTP 预检和启动结果复用同一个错误响应 lambda；选区预检只做越界/启用计数扫描、不分配指针 vector；成功日志（含任务列表）收进 `task_executor` 内打一次，返回值瘦成错误码 + 失败定位 `{index,type}`，`tracker` 改引用并删除 `client_type` 默认值。同步删测试对失败 `appended` 的断言。

---

# 二、测试问题清单（与代码分开）

### T1. 目录探测测试硬编码 Linux 库名与固定 `/tmp` 路径，Windows 优先项目下跨平台必挂
- **严重度：高｜修复风险：低**
- **位置**：`webui/tests/test_core_adapter.cpp:515-557`（`:522,525,533` 写死 `libMaaCore.so`）、`:578-580`（Native 固定 `user_dir` 且不清理）。
- **减法方案**：平台库名用 `#if _WIN32 / __APPLE__ / Linux` 选择，与 `core_paths.cpp` 一致；全部临时目录改用随机唯一、RAII 自动清理的 `TempDir`（Native 的 `user_dir` 也一样，避免并发测试共享 core `cache/`、`debug/`）。

### T2. 环境门控“跳过即 PASS”，连环境变量给错路径也静默 PASS，制造假绿
- **严重度：高｜修复风险：低**
- **位置**：`webui/tests/test_core_adapter.cpp:565-571`；`webui/tests/test_recruit_tags.cpp:462-472`。
- **证据**：未设 env 时 `return`（recruit 连 `[SKIP]` 打印都没有），doctest 计为 passed、报告 `0 skipped`；recruit 测试在 env 已设但 `recruitment.json` 不存在时同样直接 `return` 通过。默认 CI 下 `CoreNative` 几乎从未实例化。
- **减法方案**：
  - env 一旦显式给出，`REQUIRE(probe.found)`、`REQUIRE(is_regular_file(recruitment.json))`，配置错必须失败。
  - 未设 env 的 Native 契约用例若希望 CTest 如实显示跳过，可拆一个独立的 `maaweb-native-tests` 小可执行文件配 CTest `SKIP_RETURN_CODE`；不必为此把全部 doctest 拆成多进程（避免 Native 全局状态被多进程反复装载）。
  - 给默认测试补 2 个**不需要真 MaaCore** 的 `CoreNative::load` 负向测试：不存在的库路径 → `code=="lib_missing"`，临时文本假动态库 → `code=="dlopen_failed"`。这让 `CoreLoadResult.code` 的契约真正被测到。

### T3. 真正容易出 bug 的纯逻辑反而零单测，线上缺陷在 1270 条断言全绿下存在
- **严重度：中｜修复风险：低**
- **位置与缺口**：
  - `webui/src/tasks/queue_control.cpp:16-91`：`normalized_current_queue` 和 `apply_live_param_changes` 无任何直接测试；部分下发后第 N 条被拒的行为完全没锁定。纯函数无需 HTTP，不违反 `AGENTS.md`“HTTP 靠冒烟、不立覆盖率 KPI”。
  - `webui/src/tasks/start_coordinator.cpp:263-292`：自动连接成功后 `start_task_queue` 失败 → WS `start_failed {phase:"start", ...}` 这一 001 明确契约完全没测；现有 `test_start_coordinator.cpp` 只测了成功、`phase:"connect"` 失败、取消、未配置。`begin` 的三个提交失败枚举分支也无断言。
  - 本报告 C1–C6、C9、C12 都已给出确定的最小复现（其中 C1、C3 修复时已补回归测试，其余现有测试未抓）。
- **减法方案**：不铺 HTTP 测试大网，只补约 8–10 个高信噪比用例：复用 `test_task_executor.cpp:85-121` 已有的注错 Stub 模式直接测 `queue_control` 和 `StartCoordinator`；为 C4、C5、C9 各留 1 个最小回归测试（C1、C3 已在修复提交中补齐）。

### T4. 把 `CoreStub` 私有行为和演示脚本当成“公共 Adapter 契约”，且注释与上游事实相反
- **严重度：中｜修复风险：低**
- **位置**：`webui/include/core/maa_core_adapter.h:74-75`；`webui/tests/test_core_adapter.cpp:121,142-160,186-193,246-306,325-366,613-618`。
- **证据与减法**：
  - 头注释说“契约测试同套用例跑两实现”，实际 Stub 跑 16 个用例、Native 另写一套不同断言。`test:253` 断言数组 params 被拒只符合 Stub（见 C17），`start` 前置检查也只是 Stub 行为。
  - `test:325-366` 锁死演示回放脚本精确 `3+12=15` 个事件和第 0～11 下标的消息类型，`version()=="stub"`、`"STUB-DEVICE"` 也逐字对拍——Stub 演示脚本加一个事件就大面积红，对真 core 零防漂移作用。保留 1 条粗粒度回放冒烟 + 跨实现不变量（如 `TaskChainStart` 先于对应 Completed、`finished_tasks` 覆盖提交 id）即可。
  - `test:613-614` 注释写“参数级校验在执行期，append 不拒绝”，与上游 `Assistant.cpp` 中 `if (!ptr->set_params(json)) return 0;` 的事实相反；`test:246` 标题写“运行中可改”，实际改参在 `start()` 之前；运行中改参测试只验 `true` 未验生效（对应 C17 死写）。
  - `test:186-193` 未装载调 `async_connect` 已同步返回 `<=0`，却再 `sleep_for(50ms)` 断言无事件，纯自证耗时，删 sleep 并入同步返回值用例。

### T5. 显然测试与常量镜像断言占比高，维护时只增“改表必红”噪声
- **严重度：中｜修复风险：低**
- **位置与减法**：
  - `webui/tests/test_smoke.cpp:4-7`：`CHECK(true)`。删除该用例；把全局唯一的 `DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN` 移到 `test_main.cpp`（或测试 target 编译定义），不要连 main 一起误删。
  - `webui/tests/test_tasks.cpp:70-209`：约 100 多行把 `task_registry.cpp` 静态表的 20 数量、8 个结构化类型名单、`default/enum/min` 原样抄进断言。保留 `describe_task_types` 1 个代表类型/字段验证 JSON 键与类型序列化，以及 `:327-458` 真正测校验分支的用例。
  - `test_tasks.cpp:656-658`：由同一个 `b` 构造两份完全相同对象再断言 `same_queue_structure` 为真，纯自反恒真测试，删。
  - `test_tasks.cpp:668-679`：循环给 Stub 传空 `{}` 验证 20 型；Stub 根本不查 params，这个循环只是在比对 C17 的两份手抄字符串名单。合并成单一来源后删除该测试。
  - `webui/tests/test_recruit_tags.cpp:176-188`：`expected_prefer` 由生产常量 `kPreferCandidateTagIds` 生成，再去断言由同一常量生成的 `prefer_tag_ids`，纯同义反复，根本没独立验证 WPF 16 个 Tag 的内容和顺序。把期望改成独立字面量数组，并补一个“客户端缺其中 2 个候选 Tag 时按原顺序剔除”用例。`:131-141` 对 4 行路径字面量的对拍信号极低，可并入主快照测试。

### T6. 自证性假想时序与“暖缓存伪并发”测试给人虚假信心
- **严重度：中｜修复风险：低**
- **位置**：
  - `webui/tests/test_event_normalizer.cpp:281-285`：先发 `TaskChainCompleted(task_id=7)`，再发同一 task 的 `ConfirmTheme`，只为观察私有 `switch_theme_targets_` 已清空——真实 core 不会在链完成后再发该链的子任务完成事件。内存清理改由 C20 的正常生命周期保证即可，删这条不可能序列断言。
  - `webui/tests/test_recruit_tags.cpp:432-448`：线程启动前缓存已暖好、线程内命中缓存分支、client_type 不变，名字叫“并发读取”却完全没测冷缓存并发重建；改为多线程同时冷读未缓存客户端键并校验每次完整快照，否则改名如实描述。`:451-460` 空目录 `available=false` 又与 `:321-337` 重复，可删。
  - `webui/tests/test_start_coordinator.cpp:351-355`：取消后固定 sleep 80ms 再断言未启动——若未来出现延迟 100ms 的错误启动 bug 测试照样绿。用可控 worker 同步屏障/在协调器处理完该 call_id 后确认再断言，不靠魔法时长证阴性。

### T7. `test_shell_target.cpp` 复制粘贴多，却没测鉴权头和关键分类分支
- **严重度：中｜修复风险：低**
- **位置**：`webui/tests/test_shell_target.cpp:65-73,204-293`；被测 `webui/src/main/shell_target.cpp:62-69,126-175,190-195`。
- **证据与减法**：5 段几乎相同的 `ProbeServer` 构造代码各测一个响应，而 `direct_target` 永远 `token=""`，导致 `Authorization: Bearer` 分支从未被测；`403`、合法 JSON 但缺 `webui_version`/`core_mode` 的 `Foreign`、非 `core_not_ready` 的 503、`/api/shutdown` 返回 4xx/5xx、IPv6 `::` URL 方括号也都未测。`:204-212` 单测 `read_config_readonly` 缺失路径又被前面的 `resolve_shell_target` 缺失用例重复覆盖。
- **减法方案**：5 段合成 `{status, body, expected_kind}` 表驱动循环，用省下的行数补齐上述分支并断言服务端收到的 `Authorization` 头；删掉 `:204-212` 重复用例。

### T8. `EventBus` 测试依赖测试专用同步缝 `drain_once`，真实后台 drain 反而只被弱断言
- **严重度：中｜修复风险：中**
- **位置**：`webui/tests/test_event_bus.cpp:56-128,209-228`；`webui/include/bus/event_bus.h:57-58`；`webui/src/bus/event_bus.cpp:207-219`。
- **证据**：前 5 个用例全部不 `start()`、靠手动 `drain_once()` 驱动，且专门测了“未 start 时 request_stop_and_drain”这一生产不可达分支；唯一 `start()` 用例在结束时只检查日志里**出现过一次** heartbeat，没验证发了 10 条是否按序处理 10 条。`:227` 注释声称“停机后不再接受消费”，实际 `publish`/`drain_once` 仍可工作。`:105-114` 测空 `broadcast` 分支，而生产 `daemon_app.cpp:141` 恒传非空 lambda（空 `events_log` 则是真实降级，值得保留）。
- **减法方案**：把顺序、payload 透传、listener 扇出、停机残余排空迁移到 `start()` + 条件变量 Collector（等待精确条数，禁止 sleep）；保留空 logger 降级测试，删纯假想空 broadcast 用例并修正 `:227` 注释。测试迁走后从 `EventBus` 公共接口**删掉 `drain_once()`** 和 `request_stop_and_drain` 的未启动排空分支，纯减法生产代码并消除 C7 中提到的多线程误用隐患。

### T9. 断言钉死内部实现次数、纯测试字段和仅供人读的中文日志文案
- **严重度：低｜修复风险：低**
- **位置**：`webui/tests/test_task_executor.cpp:211,278-283,305-310`；`webui/tests/test_config.cpp:175,215`；`webui/tests/test_core_adapter.cpp:538,548`；`webui/tests/test_tasks.cpp:469`。
- **证据与减法**：
  - 启动失败路径断言 `result.appended == 1/2`（见 C27）和 `clear_calls == 1/2`：业务契约是“失败后 core 待跑队列已清空”，同测试后两行用 `stub.start()==false` 已经验证了行为；精确清空次数断言只会妨碍简化回滚代码。删次数断言、保留状态断言。
  - `test_config` 断言 `error` 包含 `"不支持的配置版本"`、`"备份不可用"`，而 001 明确 `error` 仅供日志。改为断言稳定的 `InitResult.ok == false`（或在 InitResult 引入稳定 reason 时断言它），不要为测试增加新 wire 码。
  - `missing.size()` 改为断言对外有用的 `detail` 内容（见 C23）；删掉 `server_for_client_type("unknown")` 假想输入断言（见 C24）。
- **顺手补低成本高价值小断言**：非 Windows 下配置文件权限确为 `0600`；注错 Stub 增加 `fail_clear` 补一条启动前 `clear_tasks()` 失败不追加任务的用例。

### T10. 测试辅助设施五份复制、用例块复制粘贴，淹没真正的业务断言
- **严重度：低｜修复风险：低**
- **位置与减法**：
  - `TempDir`/`make_temp_dir` 重复 5 份（`test_config.cpp`、`test_shell_target.cpp`、`test_recruit_tags.cpp`、`test_tasks.cpp`、`test_start_coordinator.cpp`）；`Collector` 在 `test_core_adapter.cpp:38-83` 与 `test_task_executor.cpp:33-70` 近乎逐字重复；`eventually_true` 三份、`fast_stub` 两份、`write_text/make_doc` 两份。
  - 新建 `webui/tests/test_util.h` 统一存放（符合“禁在 `src/` 建头文件”的规则），预计净删 200+ 行样板。注意 C6 修复后可删掉 Stub 连接成功路径上的 `eventually_true(connected)`，但 `running()` 异步收敛仍保留 condvar 等待。
  - `test_tasks.cpp:254-295`、`:327-458` 十几个手抄 `{}` 块压成 `{type, params, field, reason}` 表驱动循环（`test_config.cpp:250-297` 已有现成范式）。
  - 单可执行文件保留即可（避免 Native 全局状态被多进程反复装载），无需为了 `ctest -R` 盲目接 `doctest_discover_tests`。

---

# 三、文档与注释问题清单（单独列出）

### D1. `AGENTS.md` 进度与运行命令严重过期，会误导 agent 在无显示环境下启动 GUI，参考源码路径也算错
- **严重度：高｜修复风险：低**
- **位置与证据**：
  - `AGENTS.md:5,29,30` 写 M4 未装配、desktop 是占位、`entry` 两种模式都跑 daemon；实际 `entry/CMakeLists.txt:4` 链接 `MaaWebDesktop`，`entry/src/main.cpp:266-295` 默认走 spawn + `run_shell`，`desktop/src/shell.cpp` 已是完整 WebView 窗口。本文自己的 `AGENTS.md:35` 也已写 M4 落地，同文打架。
  - `AGENTS.md:55` 注释写“`--no-gui` 与默认行为相同，均直接运行 daemon”，照此操作默认会尝试打开 WebView。
  - `AGENTS.md:78` 仍只列 3 个测试文件，写“M3 任务队列测试接入时补入”，实际已有 11 个测试源文件。
  - `AGENTS.md:85` 基准根目录写 `~/Repo/MaaAssistantArknights/src`，随后 `:87` 写 `include/AsstCaller.h`、`:88` 写 `src/MaaWpfGui/...`，拼出来是 `src/include` 与 `src/src` 两个不存在路径。`:94` 现行计划索引漏掉 `005-library` 和 `011–020`。
- **最小减法**：更新进度为“M4 窗口/DevTools/entry 双栈与 `/api/shutdown` 已落地；托盘、缩托盘常驻、Copilot 待做”；同步 `desktop`/`entry` 表行、`:55` 命令注释、`README.md:3` 进度头；测试清单改为指向 `webui/tests/CMakeLists.txt` 而非手抄文件名；参考根目录去掉 `/src` 并标为本地示例路径；计划索引指向 `docs/plan/` 或补全文件名。

### D2. 架构事实来源 `001` 多处与代码/决策现状冲突（库加载拓扑、loopback、模块依赖、config）
- **严重度：高｜修复风险：低**
- **位置与证据**：
  - `docs/plan/001-architecture.md:31` 写“两个 SHARED 库按模式各取所需，`--no-gui` 不碰 desktop”。但 `entry` 同时 `DT_NEEDED` 链接两库，OS loader 在 `main` 前就会把 `MaaWebDesktop` 及 webview 依赖都加载；`005-library-loading-checks.md:74` 自己也承认 `--no-gui` 受 desktop 库牵连。
  - `AGENTS.md:35`、`001:20` 写壳与 daemon“只允许 loopback HTTP/WS”；实际 `webui/src/main/shell_target.cpp:25-32,103-110` 对显式非回环监听 host 直接用该 host 探测与拼窗口 URL，`test_shell_target.cpp:144-157` 专门验证连 `10.0.0.5`。
  - `001:54` 写 `bus`“不感知 `http`/`tasks`”，实际 `bus/event_normalizer` 与 `tasks/TaskRunTracker` 双向引用（见 C18）；`http_api_*` 被描述成只做简单解析映射，实际持 `runtime_mutex` 做完整断连/热更/自动启动编排；`001:49` 写 config“防抖落盘、版本号迁移”，实际是同步立即 `tmp+rename`、版本不识别直接拒启。
- **最小减法**：
  - 对“单二进制同时链接两 SHARED 库但声称按模式加载”需做一个明确裁决：要么修改 `000/001` 决策措辞承认“源码分支不调用 desktop，但 loader 当前同时装载两库（解耦见 library-loading 计划）”；要么真正运行时 `dlopen` desktop 库——不能只在文档里维持假象。
  - loopback 规则改写为真实策略（通配地址映射回环、显式非回环 host 按 host 连接并附 token），同步 `000`/D3 文字。
  - 分层依赖在 C18 重构前如实写双向耦合，`http_api_*` 改为“不持有组件生命周期，在注入的 `runtime_mutex` 内串行化操作”；config 改为“同步原子落盘、`.bak` 滚动恢复与 version 校验拒启”。

### D3. `001` 手抄 C++ 接口和 REST 契约已多处失真，继续双源维护只会更漂
- **严重度：高｜修复风险：低**
- **位置与证据**：
  - `001:60-98` 代码块漏了已上线的 `disconnect()`；`:91` 使用头文件里不存在的 `TaskType`，`:96` 使用不存在的 `Image`（实际是 `vector<uint8_t>`）；`:66,100` 说 `InstanceOptionKey` 在 `core/asst_msg.h`，实际在 `core/maa_core_adapter.h:29`（`asst/README.md:13` 和 `AGENTS.md:36` 反而写对）。
  - `001:151` 写“Start/Stop 返回后无半启动状态可读”，但 `:158` 又正确写 Stop 异步收敛，`AsstStop` 返回时 `running` 仍可为 true；`:151` 还漏了 core 装载窗口 `/api/status` 返回 `503 core_not_ready` 及 `"core_mode":"none"` 只是永不触发的未注入占位（见 C16）。
  - `001:133` 可靠帧列表漏了 `async_call`（`:143` 写对）；`001:163` 路径列漏列已注册 501 的 `POST /api/copilot/upload`。
- **最小减法**：删掉手抄 C++ 声明块，改成“签名以 `maa_core_adapter.h` 为准 + 方法语义不变量表”；REST 表修正上述 503/stop/`async_call`/copilot 条目，收敛到单一列表，删除互为副本的两处背压描述。

### D4. 里程碑状态互相矛盾，`013` 保留 S1 前的“当前偏差”清单，照着改会让代码回退
- **严重度：高｜修复风险：低**
- **位置与证据**：
  - `002-mvp.md` M3 条目全部 `[x]`，但 `002:5`、`000:4`、`AGENTS.md:5`、`README.md:3`、`001:4` 仍写 M3 进行中/native 收尾进行中；`010:14` 写 M3 可关闭，`005-m3-frontend.md:3-4` 仍写“最后一条未勾选、010 进行中”。
  - `002-mvp.md:73` 明说窗口、DevTools、entry 双栈已落地，紧接着 `:75-76` 却仍是 `- [ ]`；`:76` 把待做托盘和已完成窗口混在一项里，`:80` 验收又混入“托盘重开可接管”。
  - `013-task-settings-linkage.md:75-81`“当前 MaaWeb 的偏差”仍声称“连接页存 `connection.client_type`、任务暴露 `client_type`、没有全局游戏设置”，而 S1 已全部落地并在 `:117-123` 打勾。按其“收敛步骤”改代码会直接回退刚完成的单源改造。
  - `011-taskqueue-parity.md:19,26` 也说运行态/队列消费“仍待做”，而同文 `:45-48` 已全部勾选。
- **最小减法**：由维护者一次性裁定 M3 里程碑口径（若 native 剩余链验收不再阻塞里程碑，就把残余验证单列为 unchecked 项并关闭 M3 状态），统一上述进度头；`002:75-76` 拆成已完成的 entry/窗口/DevTools 子项 `[x]` 与未完成的托盘/缩托盘 `[ ]`，删掉“已移除 `MAAWEB_DESKTOP_URL` 临时桥接”这类过程句；`013:75-81` 只保留 S2–S4 真正未做的剩余偏差，删已落地条目。

### D5. 精确计数与文件位置指针大面积过期（删数字比追着改数字更固实）
- **严重度：中｜修复风险：低**
- **位置与证据**：
  - Stub 类型数：`002:44` 写 19 型，实际 20；`core_native.cpp:220-238` 实际 **17** 个符号、装载步骤到 ⑦，而 `002:45` 和 `005-library-loading-checks.md:63` 仍写“16 符号、六段式”（`002:61` 自己又写了第 17 符号）。
  - 测试规模：`002:47` 写 `test_core_adapter` 13 用例、20 事件序列，当前是 17 个 `TEST_CASE`、事件预算 `3+12=15`；`010:7`/`011:55`/`002:62` 写 i18n 399/437 键，当前实测 **556** 键。
  - 错位文件指针：`004-connection-settings.md:4` 和 `005-library-loading-checks.md:101` 把 `/api/connect`、`/api/status` 位置写成 `main/daemon.cpp`（实际在 `http_api_control.cpp`）；`014-resource-data-api.md:62,74` 仍说“尚无 `resources/` 模块、目录名待决”，同文 `:199` 又说已落地；`014:172` 要把端点“新增”到已存在的 `http_api_resources.cpp`；`015-outbound-http-queue.md:257` 提议补一条早已存在的 `Absent` 测试。
  - `004:24` 写 `ConnectConfig` 16 种下拉，`:43` 列了 17 项；`004:54` 待办要求补早已落地的 `screenshot_failed` i18n；`002:26` 还留着已修订的“鉴权覆盖静态、满丢最旧”旧结论。
- **最小减法**：删去用例数、键数、字段参数枚举计数等易腐数字（写“覆盖……契约”即可）；统一当前对外有语义的 20 型/17 符号事实；文件指针改指稳定符号（函数/类名）；清理已完成待办句。

### D6. 两份 `005` 编号撞车、归档文件仍被当活文档引用、不可查 `Q*` 编号在代码/测试/文档间冲突
- **严重度：中｜修复风险：低**
- **位置与证据**：
  - `docs/plan/` 同时存在 `005-library-loading-checks.md` 与 `005-m3-frontend.md`。裸写“`005`”已实际歧义：`012:80` 的“`005` Q11”指 `005-m3-frontend`，`018:101` 的“`001/005`”却指 `005-library`。
  - `006–009` 已移入 `archive/`，但 `002:62`、`003:34`、`011:5` 仍引用旧编号，`010:12` 还要求同步 `007`（归档快照本就不该追改，且该文件确实仍写旧的 `same_queue_structure` 不含 `name` 描述）。`012:80` 也要求落地时同步归档 `009`。
  - 代码注释（自有头/源）约有 **116 行**带 `Q` 编号、**75 行**带里程碑编号；去重出 36 个 Q 编号中 **21 个**在 `docs/` 与 `AGENTS.md` 完全查不到定义（如 `Q13a`、`Q14a`、`Q22a`）。与此同时 `005-m3-frontend.md:19` 又定义了一套完全不同的 `Q1–Q13`，同号不同义。`001:256` 写“与 Q4a 对齐”，读者无法靠 Q4a 查到规则，只能靠旁边的括号解释。CMake 注释（`webui/CMakeLists.txt:2,43,54`）和测试标题（`test_config` 十余处）也在传播这些编号。
  - 代码注释已有自相矛盾实例：`options.h:33,36` 仍写 `--core-dir/--skip-core` “M1 仅解析存入、M2 后生效”；`daemon_app.h:26` 写的启动顺序与实现（先 HTTP、再 bus、最后 core）不一致；`http_server.cpp:396` 写“tasks/start/stop 已落地，其余保持占位”，实际只剩 copilot 占位。
- **最小减法**：把未归档的 `005-library-loading-checks.md` 重命名为未占用编号（如 `021-library-loading-checks.md`），所有跨文档引用写完整文件名；活契约只同步 `001/002/003` 等现行文档，归档目录不再要求同步；代码、测试名和 CMake 注释里的 `Q*` 标签直接删掉、保留直白中文规则（测试中文标题本身已完整描述规则），文档里的 `Q4a` 替换为旁边已有的规则文字。保留 `000` 中正式定义的 `D1–D22`；`D-a~d` 若要保留，在 `000` 补一行对照，否则也改写为直白说明。

### D7. 核心文档出现 1,200–1,800 字符的单行表格单元格和四份公招词典全文复述
- **严重度：中｜修复风险：低**
- **位置与证据**：
  - `001:156` 单行约 1846 字符，把 `Roguelike` 24 个字段名和枚举候选从 `task_registry.cpp` 又抄一遍（前端 `param-layout.ts` 还有第三份展示信息）；`001:157`（约 1661）、`:162`（约 1677）、`:161`（约 1195）同样把全部流程和错误码塞进一个表格格子。
  - 公招 Tag 词典同一套实现细节在 `001:162`、`002-mvp.md:69`（约 1029 字符）、`011-taskqueue-parity.md:125`（约 1085 字符）、`014-resource-data-api.md:199` 重复四遍。
  - `001:139`（约 1136 字符单段）、`:253`（约 1200 字符单段）、`:54` 同样主题混杂、切片代号（`013 S1`、`P2.0`）与现行契约交织。
- **最小减法**：
  - REST 表格单元格只保留“JSON 骨架 + 关键不变量 + 错误码”，删掉 `Roguelike` 字段/枚举抄写并指向 `task_registry`（或前端 descriptor 事实源），正文中的 `P2.0`/`S1` 批次代号去掉。
  - `:139` 按“负载结构 / ExtraInfo 与 Error / ProcessTask 过滤 / SwitchTheme”拆成 4 条短 bullet；`:253` 按“表单与布局 / 队列交互 / 保存与同步 / 自动连接与断开”拆短。
  - 公招词典把散落在 `011:125`（只解析 `tags` 不要求 `operators`、labels 是语言无关多语言表无需传 `lang`）和 `014:199`（后续 stages 复用同一 `bind_resources_api`）的两点独有信息收编进 `001:162` 后，`002/011/014` 各只留 1–2 行进度 + 指向 `001`。

### D8. 上游精确行号引用、个人机器冒烟流水账、`005-library` 用 `[x]` 冒充已完成与 `.NET` 无关细节
- **严重度：中｜修复风险：低**
- **位置与减法**：
  - 上游行号引用：`Assistant.cpp:707-744`、`:330`、`:176-259`、`AdbController.cpp:1338` 等（分布在 `001:104`、`002:44-45`、多个 core 源码注释与测试注释中），上游一同步就漂。统一改为“`Assistant` 停止逻辑 / `Assistant::append_task`”这类文件+符号引用。
  - `docs/plan/010-m3-frontend-wrapup.md:5-12` 堆积个人机器细节（`/run/user/1000/wayland-1`、理智 `148→142`、精确到 0.1s 的耗时、具体掉落材料）和 5 行已完成的“改了哪个文档哪句话” checklist。压缩为 3–4 行结论：已验哪些链、因 `MaaFw` 限制使用 `start_game_enabled=false`、尚待验证哪几项及日期；剩余验收项归入 `002` 一处跟踪。
  - `002-mvp.md:6` 一句约 717 字符的“追加……原追加：……”补丁套娃，拆成两条事实或直接删（`001` REST 表已有完整契约）。
  - `docs/plan/005-library-loading-checks.md`：`:5` 写“尚未实现”，`:14-56` 原版 WPF 调研事实却几乎全用 `- [x]`，极易误读成 MaaWeb 已完成。上游事实改普通 `-`；E 节（`:43-56`）关于 `.NET Host`、`hostfxr_main` 参数污染和 `app.manifest` 的细节对无 .NET 运行时的本项目信息比极低，压成 2–3 句可借鉴要点（取舍已在下文 `:107-127` 写过）。

### D9. vendored 头 README 一处概念错误与缺同步基线
- **严重度：低｜修复风险：低**
- **位置**：`webui/include/core/asst/README.md:8-13`；引用点 `webui/src/core/core_native.cpp:3`、 `webui/include/core/asst_msg.h:3`。
- **证据**：`README:10` 写“头文件不是构建依赖”，但 `core_native.cpp` 和 `asst_msg.h` 直接 `#include` 它们并用 `decltype(&AsstXxx)` 固定函数签名。作者本意只是“构建期不链接 MaaCore 动态库”。`:8` 把个人路径 `~/Repo/...` 混入事实来源。
- **最小减法**：改为“头文件仅作编译期声明与 ABI 类型依据，构建期不链接 MaaCore 动态库”；补一行当前 vendored 基线的上游 commit 短哈希或日期。经核对，本仓 `AsstPort.h` 与本地最新上游一致，`AsstCaller.h` 仅少上游 2026-12-27 新增的 `AsstEvalOcr` 声明（不影响现有任何签名/布局，当前未使用，下次例行同步再 copy 即可，本次审查不动 vendored 头）。

---

# 四、不要当成“屎山”误删的防御与测试

这次审查有几处**看起来像多余防御，实则承担明确契约**，重构时务必保留：

1. **HTTP 先于 core 装载启动 + 启动窗口 `/api/status` 返回 503 `core_not_ready` 及对应的 `core_adapter == nullptr` 检查**（`daemon_app.cpp:131-219`、`http_api_control.cpp`）。这是为了在 Native 装载数秒窗口内先占住监听端口，让第二个壳探测到 `Starting` 并复用该 daemon，而不是再 spawn 一个注定 bind 冲突的进程（`shell_target.cpp:163-170`）。不要为了删空指针检查把 core 装载挪到 HTTP bind 之前；只需修正 `daemon_app.h:26` 的过期顺序注释。
2. **规则 2 与规则 3 核心红线已合规，别在清理时破坏**：
   - Native 仅运行时 `dlopen/LoadLibrary`，无构建期链接 MaaCore，析构不 `dlclose`，`disconnect` 重建实例不需重新 `LoadResource`。
   - 回调 trampoline 只把字符串交给 `EventBus::publish_raw` 拷贝入队，无 JSON 解析、无业务锁链、无 HTTP/IO。
3. **静态 SPA 壳放开、只鉴权 `/api` 与 `/ws` 是既定 D15 决策**，不是安全漏洞；手动 Stop 异步收敛、不发 `AllTasksCompleted`，以及 `clear_tasks` 回滚语义也都是明确契约，不要为了“同步状态整齐”改成阻塞 Stop 或伪造完成事件。
4. **高信噪比测试应保留**：
   - `test_ws_frame_queue.cpp` 全部 3 例；
   - `test_tasks.cpp:327-458` 的参数校验分支测试；
   - `test_config.cpp` 的 `.bak` 恢复、`version` 不支持不采纳备份、写盘失败内存不变测试（只需去掉中文日志子串耦合）；
   - `test_task_executor.cpp` 的选区顺序与 append/start 回滚主流程测试（只删精确内部调用次数和失败 `appended` 断言）。
   - 本次审查未发现典型的“验证已删除旧行为不存在”的虚空测试，`test_tasks.cpp:203-209` 这类“descriptor 不含派生字段”守护的是**现行契约**，不要误删。

---

# 五、建议的重构落地批次（按收益/风险排序）

建议不要一次性大改，按以下 5 个独立可验收批次推进，每批坚持净删代码行优先：

1. **第一批：修已复现的正确性 bug（每项独立 commit，先补回归测试）**
   - ~~C1 配置 `listen` 崩溃、C2 截图/断连句柄 UAF、C3 Tracker 跨轮清理~~（已完成并归档至 `archive/021-refactor-1-c1-c3.md`）。
   - 剩余：C4 `token_equal`、C5 Stub 队列覆盖、C6 Stub `connected_` 时序、C9 纯校验前置、C10 WS 告警风暴、C14 WS 关闭顺序。
   - 验收：新回归测试在修复前红、修复后绿；`build` 与 `build-embed` 双构建 `ctest` 通过；`/tmp` 隔离 Stub 下跑并发截图+断连、并发重复 `/api/shutdown`（对应 C 列表中的 shutdown 修复，若不在首批需先临时避免并发连发）和非法 PUT 不断连冒烟。

> 补充提醒：`POST /api/shutdown` 的 detached 80ms 线程问题（位置 `http_api_control.cpp:68-75` + `main/daemon.cpp:29,38`）在上文按严重度未单列编号，但证据充分：每次请求 spawn 一个 detach 线程睡 80ms 后调用捕获自栈上 `ShutdownSignal` 的 `std::function`，多请求叠加时后续线程可能在 daemon 快速停机、`ShutdownSignal` 析构后醒来调用（Linux 向已关闭甚至复用的 fd write，Windows 锁已析构 mutex）。它与 C11 同属中严重度、中风险修复：用 `HttpServer` 持有的一次性可 join 任务/单 worker + `atomic_flag` 去重替代无限 detach 线程，并保留“先写出 202 再触发停机”的时序。建议放入第一批一并修。

2. **第二批：纯结构性减法，不改外部正常契约**
   - C7 `EventBus` 异常边界（连带 T8 去 `drain_once`）、C8 `FieldKind::Json` 校验、C15 `queue_control` 复用、C16 `HttpServer` 路由样板与死钩子清理、C17 的 Stub 单槽与参数校验统一部分、C20–C26 低风险清理。
   - C11 热更新回滚补偿、C12 connect 参数口径统一、C13 `StartCoordinator` 去缓存这三个涉及明确边界语义的改动，在动手前先确认本报告列出的口径选项（建议：C11 采用逆序补偿回滚；C12 的 `extras:null` 视为缺席、`{}` 跳过、非字符串可选字段 400；C13 按同锁提交+单 pending 结果收敛）。
   - 验收：除明确批准的失败边界变化外 HTTP/WS 输出等价；净删代码行显著大于新增行；curl/wscat 冒烟覆盖鉴权、SPA fallback、队列热更、Start/Stop/Disconnect、Shutdown。

3. **第三批：边界与构建结构调整（风险稍高，单独 PR）**
   - C18 `bus ↔ tasks` 解耦、C19 内部实现库与导出 `MaaWebUI` 分离 + `BUILD_TESTING`。
   - 验收：Linux 隐藏内部符号后 `nm -D` 只剩预期入口；重点做一次 **Windows MSVC 构建验证**（确认测试链接与库名用例通过，顺带覆盖 T1）。

4. **第四批：测试信噪比整治**
   - 顺序：T1/T2（跨平台与门控假绿）→ T3（补关键缺口）→ T4/T5/T6（删 Stub 剧本锁死、常量镜像、自证时序）→ T7/T8/T9/T10（合并样板到 `tests/test_util.h`、迁到真实 drain 线程）。

5. **第五批：文档与注释一次性对齐**
   - D1–D5 先修会误导行为的错事实与过期清单（其中 D2 的 SHARED 库加载、D4 的 M3 关闭口径需你拍板后再落笔）；D6 做文件改名消歧和全代码/CMake/测试的 `Q*` 编号清洗；D7–D9 做长段拆分、去四份重复和上游符号名替换。

另外，所有批次在报告/CI 输出中都应明确区分“Native 子集已运行通过”与“Native 子集未启用”，不要再引用当前会吞掉跳过状态的单一 `ctest` 绿勾。
