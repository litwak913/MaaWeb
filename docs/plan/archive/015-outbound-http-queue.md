# 015 · 出站 HTTP 与 HttpQueue（libcurl）

> 015-A/B/C 已归档。macOS 构建与 TLS 信任链验证见 [003 平台与分发](../003-backlog.md#平台与分发)，当前契约见 [001](../001-architecture.md)。

> 基准：`MaaWpfGui/Main/AsstProxy.cs`（`ProcReportRequest`）、`Services/Web/GameDataReportService.cs`、`Services/Web/HttpService.cs`、`Services/ExternalNotification/*`、`Services/RemoteControl/RemoteControlService.cs`、`Services/Web/YituliuApiService.cs`、`Helper/CopilotHelper.cs`；MaaCore `Task/ReportDataTask.cpp`、`Task/Fight/StageDropsTaskPlugin.cpp`、`Task/Miscellaneous/AutoRecruitTask.cpp`。
> 进度（2026-12-30）：**015-A/B/C 已完成**（libcurl 同步传输、壳探测与停机、HttpQueue、ReportRequest、配置与事件）。Linux 开发与嵌入构建已验证；Windows 开发/嵌入构建与 Schannel TLS 信任链验证已完成，macOS 验证待做。
> 关联：`001-architecture.md`（模块、事件流、配置 schema）、`003-backlog.md`、`011-taskqueue-parity.md`、`013-task-settings-linkage.md`、`016-copilot-parity.md`、`017-toolbox-parity.md`、`018-global-settings-parity.md`（外部通知/远程控制/第三方 OpenAPI）、`019-daily-report.md`、`020-update-parity.md`（更新/资源下载）。
> 性质：出站 HTTP 基础设施计划（模块 `net/` + 队列 + 首个业务消费者 `ReportRequest`）。**本切片只做 daemon 侧**：`net/HttpClient`、`net/HttpQueue`、`ReportRequest` 接入、第三方 id 回写与测试；不实现通知渠道、远程控制、设置页 UI 与前端渲染。

## 结论与边界

- MaaCore 发出的 `ReportRequest`（企鹅物流 / 一图流）经 `report.request` 内部事件异步投递，`events.log` 仅保留脱敏摘要。
- 出站 HTTP 分两层，职责不混：
  1. **HttpClient（传输层，接口 `net::HttpTransport`，实现 `net::CurlHttpClient`）**：同步一次请求，统一 UA、超时、TLS 校验、代理、响应大小限制、日志脱敏。**需要立即拿到响应**的调用（更新检查、MAA API、一图流 OpenAPI、作业拉取/评分等）直接用它，**不进队列**。
  2. **`net::HttpQueue`（副作用投递层）**：只服务“发出即不关心调用栈、允许失败重试”的请求：`ReportRequest` 上报、外部通知、远程控制状态上报。调用方 `enqueue` 立即返回，结果经回调/事件/日志反馈。
- **传输后端选定 libcurl**（[D23](../000-overview.md)）：证书库、代理、重定向、超时、取消由 libcurl 统一，后续资源更新与网络接口复用同一传输层。[014](014-resource-data-api.md) 的联网拉取沿用此决策。
- 队列做**有界、内存态、尽力投递**；不做持久化、重放、优先级队列、限速调度。上报与通知丢一条可接受（与 WPF 行为一致），崩溃/停机丢失待发项是显式接受的非目标。
- 队列**不承载业务策略**：是否上报、跳过条件、回退域名列表、响应头回写都由调用方（report adapter / 通知模块）决定；队列只执行 `{方法, 目标列表, 头, 体, 重试策略}` 并回报结果。
- C++ 生产代码出站 HTTP 必须经 `net/` 模块（见 [001](../001-architecture.md)），包括壳的 daemon 探测与停机。`httplib` 用于入站服务与测试。

## 事实与 MaaWpfGui 对照

### MaaCore 的 `ReportRequest`（唯一现成上报源）

- MaaCore **不直接发 HTTP**：`ReportDataTask` 只拼好 `url / headers / body / subtask`，通过 `AsstMsg::ReportRequest`（30000）发给前端。事实来源：`src/MaaCore/Task/ReportDataTask.cpp`、`Common/AsstMsg.h`。
- 当前两种 subtask：
  - `ReportToPenguinStats`：关卡掉落（`StageDropsTaskPlugin`、`StageQueueMissionCompletedTaskPlugin`）、公招结果（`AutoRecruitTask`）。请求头含 `User-Agent`、`X-Penguin-Idempotency-Key`。
  - `ReportToYituliu`：关卡掉落、公招结果。一图流 body 内含 `uuid`（yituliu id）。
- URL 来自 MaaCore 读取的 `resource/config.json`（`penguinReport.url`、`yituliuReport.recruitUrl` / `dropUrl`），MaaWeb 消费回调内的 URL，仅按域名规则追加备用目标。WPF 的 `ProcReportRequest` 用 UTF-8 JSON 构造请求体；MaaWeb 在缺少 `Content-Type` 时补上 `application/json; charset=utf-8`。
- `StageDropsTaskPlugin` 等共用 `extra_headers` 构造逻辑，可能给一图流附上企鹅授权。MaaWeb 对一图流移除 `Authorization: PenguinID …`（头名及认证方案大小写不敏感），保留其他合法头。
- 是否产生上报由 core 任务参数 `report_to_penguin / report_to_yituliu` 决定；MaaWeb 目前把这两个开关与 id 作为逐任务 params 暴露（过渡态，[013](../013-task-settings-linkage.md) 已规划收敛到全局第三方设置）。

### MaaWpfGui 的处理语义（`AsstProxy.ProcReportRequest` + `GameDataReportService`）

| 行为 | WPF 事实 | MaaWeb 实现 |
| --- | --- | --- |
| 前置跳过 | `ClientType == txwy` 跳过企鹅；`ConnectSettings.IsPCConnectConfig` 跳过企鹅与一图流 | 在 report adapter 中对 `game.client_type == "txwy"` 跳过企鹅；PC 连接模式预留判断（MaaWeb 尚无 PC 连接，条件恒假） |
| 重试 | 每域名最多 3 次，仅 5xx 重试，退避 3000ms × 1.5（固定退避，无抖动） | 队列默认每目标 3 次，仅 5xx / 429 / 网络错误重试，退避 3000ms × 1.5 + 抖动；4xx 终态 |
| 回退域名 | 企鹅失败后把 `https://penguin-stats.io` 依次替换为 `https://penguin-stats.cn`；一图流无备用 | 同上（目标列表 `[原始 url, 替换 host 后的 url]`）；一图流单目标 |
| 响应头回写 | 200 且响应含 `x-penguin-set-penguinid` 时，若 `PenguinId` 为空则写回 | 按队列 2xx 成功语义，仅企鹅最终成功响应可回写 `third_party.penguin_id`（仅当前缺失或空白时） |
| 失败提示 | 企鹅全部失败时任务日志加一条警告；一图流失败不提示 | 企鹅失败记 warning 日志并广播 `report_failed` 事件；一图流仅日志 |
| 日志 | 记录 url、headers、body（含敏感内容） | 只记录元信息（方法、host、status、耗时、尝试次数），**不落 body/头**（见日志脱敏） |
| 生命周期 | fire-and-forget，进程退出即丢 | 同：内存队列 + 停机有限排空 |

### 其它出站 HTTP（供后续复用同一层，本切片不实现）

| 场景 | 位置 | 接入方式 |
| --- | --- | --- |
| 外部通知（ServerChan / Telegram / Discord / DingTalk / Bark / Qmsg / Gotify / SMTP / 自定义 Webhook） | `Services/ExternalNotification/*` | 走 `HttpQueue`（计划见 [018](../018-global-settings-parity.md) G3；SMTP 传输按需单独评估） |
| 远程控制状态上报 / 拉任务 | `Services/RemoteControl/RemoteControlService.cs` | 状态上报走队列；拉任务/WS 推送后续见 [018](../018-global-settings-parity.md) G5 |
| 作业评分 / prts.plus 作业拉取 | `Helper/CopilotHelper.cs` | 评分/短请求 `HttpClient` 同步或按 [016](../016-copilot-parity.md) 设计；详见 [016](../016-copilot-parity.md) |
| MAA API / 更新检查 / 资源下载 / 一图流 OpenAPI / prts.plus 作业拉取 | `MaaApiService`、`MirrorChyanUpdateHelper`、`ResourceUpdater`、`YituliuApiService`、`CopilotHelper` | `HttpClient` 同步 / 下载（含 ETag 缓存由调用方处理）；更新/资源下载见 [020](../020-update-parity.md)、工具箱/干员数据见 [017](../017-toolbox-parity.md)/[018](../018-global-settings-parity.md) |

### MaaWeb 当前状态

- `net/http_client` 已由 `main/shell_target` 使用；`entry/` 仍只调用 `MaaWebUI` 的导出函数，不直接依赖 HTTP 库。
- `ReportRequest` 属 `Internal`，总线监听者可读完整请求。`InternalError` 仍属 `Unmapped`。
- 配置含可选 `third_party`，字段级 ID 回写与 `ConfigStore::apply` 整份替换共用写锁。
- 尚无前端设置页消费第三方字段；任务参数里 `report_to_*` / `*_id` 在 `task_registry.cpp` 中仍是可编辑/透传字段。

## 设计

### 1. 模块与文件落点

```text
webui/include/net/
  http_client.h      # HttpRequest / HttpResponse / HttpTransport / CurlHttpClient
  http_queue.h       # HttpJob / HttpJobResult / HttpQueue
webui/src/net/
  http_client.cpp
  http_queue.cpp
webui/include/tasks/
  report_handler.h   # ReportRequest 策略 + 响应头回写 + 失败事件
webui/src/tasks/
  report_handler.cpp
webui/src/main/
  shell_target.cpp     # daemon 探测/停机使用 net::CurlHttpClient
webui/tests/
  loopback_server.h    # 集成测试共用的 httplib::Server
  capture_log.h        # HttpClient / HttpQueue 日志脱敏断言
  test_http_client.cpp
  test_http_queue.cpp
  test_report_handler.cpp
  test_shell_target.cpp # 改：假 daemon 仍用 httplib::Server，客户端走 libcurl
```

- 依赖方向：`net` 仅消费 libcurl、spdlog 和 `main/version.h` 的版本常量，不感知 `config` / `bus` / `tasks`；`tasks/report_handler` 依赖 `net::HttpQueue`、`bus`、`config`；`app` 组合根装配并注入。头文件在 `include/`、实现镜像在 `src/`。
- 队列由 `DaemonApp` 直接注入 `ReportHandler`，未扩展 `DaemonContext` 或新增 REST 端点。

### 2. `HttpClient`（libcurl 传输层）

接口见 [http_client.h](../../../webui/include/net/http_client.h)，实现见 [http_client.cpp](../../../webui/src/net/http_client.cpp)。

- `HttpTransport::send(const HttpRequest&, std::stop_token)` 同步返回 `HttpResponse`，无自动重试。函数局部静态对象管理 `curl_global_init` / `curl_global_cleanup`，并发请求各自持有 easy handle，设置 `CURLOPT_NOSIGNAL`。发送前和传输进度回调中检查取消。
- GET、HEAD 不带正文；POST（默认）、PUT、PATCH、DELETE 支持二进制正文。默认 UA `MaaWeb/<kWebUiVersion>`，显式头优先。连接/总超时默认 5 s / 15 s，必须为正数。默认使用环境代理。
- 仅允许 HTTP(S)，拒绝 URL 内嵌凭据，验证 TLS 证书和主机名。默认不跟随重定向；显式开启时最多 5 跳，HTTPS 禁止降级。自定义敏感头可能随跨主机重定向转发，此类请求须保持关闭。
- `transport_ok` 包含 HTTP 4xx/5xx。响应头取最终响应，小写键名、保留重复值。写回调保留前 `max_response_bytes` 字节（默认 256 KiB），超限立即中断并置 `body_truncated`；定长和分块响应语义一致。主动截断仍视为传输成功，解析 JSON 等需要完整正文的调用方须先检查截断标记。
- 调用方按 `HttpError` 区分连接失败、超时、取消等；`curl_code` 只用于诊断（含主动截断时的写入中断码），`error` 为脱敏摘要。
- `vcpkg.json` 使用 `curl` 默认特性；`MaaWebUIInternal` 私有链接 `CURL::libcurl`，供共享库和测试复用。当前 baseline 为 curl 8.24.0，Windows 桌面用 Schannel，Linux/macOS 用 OpenSSL（macOS 启用 Apple SecTrust）。不随包附带 CA bundle。

### 3. `HttpQueue`（副作用投递队列）

接口与默认值见 [http_queue.h](../../../webui/include/net/http_queue.h)，实现见 [http_queue.cpp](../../../webui/src/net/http_queue.cpp)。构造时启动 worker，注入的 `HttpTransport` 须覆盖队列整个生命周期。

- **成功判定**：`200 <= status < 300` 且 `transport_ok`。response body 不参与判定。
- **重试判定**：网络错误、超时、TLS 失败、`status >= 500` 和启用 `retry_on_429` 时的 429 可重试。每目标默认最多 3 次（含首次），退避 3000ms × 1.5，均匀抖动 ±20%。`Retry-After`（秒或 HTTP-date）优先且不加抖动，两种延迟都受 `backoff_max_ms` 限制（默认 30s）。重试和回退复用同一份 body 与 headers（含 core 给的 `X-Penguin-Idempotency-Key`）。
- **目标回退**：可重试错误用尽次数后立即切下一目标，重置退避和单目标次数。其他 4xx 仅在 `fallback_on_client_error=true` 时直接回退。3xx、非法请求、初始化失败、取消均直接结束。`attempts` 跨目标累计，`target_index` 仅成功时有效。
- **并发与背压**：默认 1 个 worker 串行消费 FIFO，退避中的任务仍占用 worker。`QueueOptions` 可调 worker 数和待发容量（默认 64），两者均须大于零。`enqueue` 不等待网络或空位；满时淘汰最旧待发项并返回 true。非法目标、非法重试参数或停机后提交返回 false。目标校验复用 `valid_http_url`，任一不合法即整项拒绝。
- **停机**：`stop()` 拒收并丢弃待发项，默认给在途任务 2 秒排空；超时通过 `stop_token` 中断退避并请求取消传输。预算不含取消生效和 join 等待；所有线程退出后才返回。允许重复调用，析构自动调用。daemon 先停出站队列再排空总线，见 §8。
- **回调与统计**：已开始的任务在 worker 线程锁外回调一次，回调须非阻塞且不得停止或销毁队列。回调异常只记日志。`failed` 包含在途取消（`cancelled=true`），`dropped` 只计满载淘汰和停机丢弃的待发项，这些任务不回调。未接收的提交不计入统计。
- **不持久化**：进程退出/崩溃丢失未发任务。
- **响应头保留**：只保留最后一次请求的响应头（小写键名）供回调读取；不保存 body。

### 4. 日志脱敏规则（强制）

- 传输层只记录方法、`scheme://host`、HTTP 状态、curl 错误码、耗时。路径可能携带 webhook 凭据，整段省略。队列可另记 `source/subtask`、尝试序号和目标序号。
- **不记录**完整 URL 查询串（可能含 token）、不记录 `Authorization` / `Cookie` / 自定义头、不记录请求体与响应体。
- 失败摘要 `error` 用 curl 错误名/短文本 + host，不含原始 URL；`events.log` 同样遵守（`ReportRequest` 的内部事件只落 `subtask/url_host` 摘要，不落 body/headers）。
- 后续通知渠道的 webhook/token URL 同样受此规则保护。

### 5. `ReportRequest` 接入（report adapter）

- **事件路由**：`EventNormalizer` 把 `ReportRequest` 归一化为 `NormalizeKind::Internal` 事件 `report.request`，payload `{ts, subtask, url, headers, body}`。`EventBus` 只通知监听者，**不广播 WS**。`events.log` 仅记 `{type:"report.request", data:{subtask, url_host}}`，未知子任务名记为 `unknown`；非法 JSON 或非对象只记 `invalid` 和消息编号，异常日志不输出原文。
- **report adapter**（`tasks/report_handler`，在 `bus.start()` 前注册为总线监听者）收到 `report.request` 后（drain 线程内，必须非阻塞）：
  1. 校验：`subtask` 必须是 `ReportToPenguinStats` / `ReportToYituliu`，否则 debug 忽略；`url` 必须是 http/https 绝对 URL 且 body 非空，否则 warning 忽略；`headers` 只接受字符串值。
  2. 前置策略：
     - `ReportToPenguinStats` 且全局 `game.client_type == "txwy"` → 跳过并 info 日志（对齐 WPF；跳过时不上报、不广播失败）。
     - PC 连接模式判断预留钩子（当前无 PC 连接，恒 false）；条件成立时企鹅与一图流都跳过。
  3. 构造 `HttpJob`：
     - `targets`：仅企鹅上报且 libcurl 解析为 HTTPS、主机精确匹配 `penguin-stats.io` 时，追加 `penguin-stats.cn` 备用目标，保留原端口、路径与查询；其他情况只用原 URL。
     - `retry.fallback_on_client_error = true`（企鹅，对齐 WPF 的域名回退）；一图流 `false`。
     - `on_result`：
       - `cancelled`：停机取消，跳过失败提示。
       - 成功：企鹅取首个非空、只含可见 ASCII 的 `x-penguin-set-penguinid`，交给后台线程回写。单个待写槽保留先到的 ID；写盘期间不持槽锁。
       - 失败：企鹅 → warning 日志 + 发布 `report_failed` 事件（见下）；一图流 → 仅 warning 日志（对齐 WPF「一图流失败不提示」）。
  4. `HttpQueue::enqueue(job)`（非阻塞）。
- **配置写回**：`ConfigStore` 增窄接口（在锁内读改写 + 同款 `.bak` + 原子写，保留未知字段）：

  ```cpp
   // 仅当 third_party.<key> 缺失或空白时写入 value；返回是否实际修改。
  // 未知/非法配置保持原样；写盘失败只记 error 日志、不更新内存。
  bool update_third_party_id_if_empty(std::string_view key, std::string value);
  ```

  仅允许 `penguin_id` / `yituliu_id`，已有非法配置块保持原样。`PUT /api/config` 仍整份替换（同一 mutex 串行），后提交的整份文档可覆盖此前写回的 ID。写回失败不影响投递结果。`ConfigStore::is_txwy()` 读取已提交客户端类型的原子快照，避免 drain 线程等待写盘。
- **失败事件**：`report_failed` 为可靠 WS 帧 `{ts, subtask, host, attempts, status?, error?}`。`host` 是原目标主机，`attempts` 跨目标累计，有最终状态码则带 `status`，否则带 `error="transport_error"`。队列统一记录失败 warning，企鹅最终失败额外发一次事件。一图流、取消、跳过和未开始的任务无失败事件。前端暂不渲染。

### 6. 配置 schema 增补（最小集，衔接 [013](../013-task-settings-linkage.md)）

`config/maaweb.json` 新增可选块（缺失时按默认值读，不强制写盘迁移）：

```jsonc
"third_party": {
  "report_to_penguin": true,   // WPF ThirdParty.ReportToPenguin 默认 true
  "penguin_id": "",
  "report_to_yituliu": true,   // WPF ThirdParty.ReportToYituliu 默认 true
  "yituliu_id": ""
}
```

- 本切片只使用 `penguin_id` 写回；`report_to_*` 与 `yituliu_id` 的读取/注入任务参数（Fight/Recruit）与设置页 UI 归 [013](../013-task-settings-linkage.md) S3 后续，落地前任务逐任务 `report_*` 字段保留为过渡真相源。
- 读取辅助函数放 `config/config_store`：`doc_third_party_penguin_id(doc)`、`doc_third_party_bool(doc, key, default)`；`PUT /api/config` 校验：`third_party` 若存在须为对象，各字段类型错误拒绝（`400 config_third_party_invalid`），未知字段透传；`make_skeleton()` 加入默认块。
- ID 不得进日志。

### 7. entry daemon 探测/停机迁移到 `HttpClient`（`shell_target.cpp`）

- [shell_target.cpp](../../../webui/src/main/shell_target.cpp) 中 `probe_daemon` / `request_daemon_shutdown` 通过 `net::CurlHttpClient` 同步直连，禁用环境代理和重定向。IPv6 主机带方括号，token 非空时附带 `Authorization: Bearer <token>`。连接和总超时均为 `max(timeout_ms, 1)`。导出接口、entry 链接依赖不变。
- `GET /api/status`：`HttpError::Connection` → `Absent`，其余传输错误 → `Failed`；401/403 → `Unauthorized`；200 校验版本与模式字段 → `Running`；503 `core_not_ready` → `Starting`；截断或无法识别 → `Foreign`。等待循环由 entry 负责。
- `POST /api/shutdown` 只发送一次，2xx 成功。测试见 [test_shell_target.cpp](../../../webui/tests/test_shell_target.cpp)。

### 8. 构建与装配

- 015-A/B 已完成传输层、队列和测试接线；015-C 在 `MaaWebUIInternal` 加入 `src/tasks/report_handler.cpp`，在 `webui/tests/CMakeLists.txt` 加入对应测试。
- `DaemonApp::Impl` 持有 `CurlHttpClient`、`HttpQueue`、`ReportHandler`，在 `bus.start()` 前注册监听者。先停入站服务、启动协调器、心跳和 core；再停队列，等回调全部退出后排空总线。总线残余请求被队列拒收，最后析构 `ReportHandler` 等待 ID 写回结束。
- 失败路径：`CurlHttpClient::available()` 检查 `curl_global_init`，初始化失败则启动时 warning 并跳过队列和上报监听者的装配，**不拒启 daemon**。

## 015-C 已确认决策

最小 `third_party` 配置及字段级回写、`Internal` 内部事件、企鹅失败 WS 通知、一图流移除企鹅授权。libcurl 沿用 vcpkg 当前 triplet；设置页和全局参数注入留给 [013 S3](../013-task-settings-linkage.md)。

## 实施步骤

- [x] 同步 `000-overview.md`（D23）与 `001-architecture.md`（模块与依赖）。
- [x] `vcpkg.json` 增 `curl`，CMake 接线；`curl_global_init` 生命周期封装在 `CurlHttpClient`。
- [x] 实现 `net/http_client`：请求/响应结构、超时、响应截断、TLS 校验、取消回调、脱敏日志；可注入 `HttpTransport`。
- [x] 迁移 `shell_target.cpp` 的 `probe_daemon` / `request_daemon_shutdown` 到 `net::CurlHttpClient`；`test_shell_target.cpp` 通过。
- [x] 实现 `net/http_queue`：有界队列、默认单 worker、重试/退避/`Retry-After`/目标回退、结果回调、`stop()` 有限排空与取消、计数统计。
- [x] 015-C 决策确认，同步 `001-architecture.md` 事件与配置。
- [x] 配置：`third_party` schema 校验/默认骨架/读取辅助/`update_third_party_id_if_empty`；`test_config.cpp` 补用例。
- [x] 事件：`NormalizeKind::Internal` + `ReportRequest` 归一化 + `EventBus` 内部分发 + 脱敏 events.log；更新 `test_event_normalizer.cpp` / `test_event_bus.cpp`。
- [x] 实现 `tasks/report_handler`：前置策略、目标列表、异步企鹅 ID 回写、失败日志与 `report_failed` 事件。
- [x] `DaemonApp` 装配与停机顺序；错误路径降级（curl 初始化失败禁上报不拒启）。
- [x] 015-B 测试：doctest + 本机 `httplib::Server` 临时端口做真实传输集成测试（重试/回退/超时/取消/响应截断），不访问外网。
- [x] 015-C 回环集成测试：`publish_raw` → 内部事件 → `ReportHandler` → `HttpQueue` → libcurl → 本机临时 HTTP 服务 → 配置落盘。
- [x] 文档收尾：[001](../001-architecture.md)（模块/依赖/事件/配置）、[003](../003-backlog.md)（通知和远程状态上报复用 HttpQueue）、[013](../013-task-settings-linkage.md)（第三方设置落地边界）、[014](014-resource-data-api.md)（联网使用同步传输层）。

## 测试清单

- [x] `HttpClient`：方法/头/体透传；UA 默认与显式覆盖；2xx/3xx/4xx/5xx 状态返回；超时；连接失败；定长与分块截断；重定向开关；取消中断；并发隔离；脱敏日志不含路径/body/头/查询串。
- [x] entry 探测/停机（`test_shell_target.cpp`）：连接被拒 → `Absent`；401/403 → `Unauthorized`；200 合法 JSON → `Running`（版本/模式解析）；非 MaaWeb JSON → `Foreign`；503 分类；超时 → `Failed`；`POST /api/shutdown` 带 Bearer 头且单次调用；现有断言全量通过。
- [x] `HttpQueue` 重试：5xx 重试至上限；4xx 不重试；429 尊重 `Retry-After`（含上限）；网络错误重试；缩短基数验证退避；重试复用同一 body/headers（幂等键不变）。
- [x] 目标回退：主目标耗尽后切备用；`fallback_on_client_error=true` 时 4xx 也回退、false 时直接终态；成功记录命中的目标下标与响应头。
- [x] 队列边界：容量满丢最旧并计数；停机后入队拒绝；`stop()` 排空在途、取消超时任务、丢弃未开始任务、不泄漏线程；空/非法 URL 入队拒绝。
- [x] report handler：txwy、PC 钩子、未知子任务和无效输入；精确主机匹配、4xx 回退、主备耗尽仅发一次失败；一图流移除企鹅授权、失败无事件；ID 回写不覆盖已有值、写盘失败不影响投递；停机取消和迟到请求无提示。
- [x] 事件：`ReportRequest` → `report.request` 仅监听者可见、不广播 WS；正常、畸形和异常路径脱敏；unmapped 样例改用 `InternalError`。
- [x] 配置：`third_party` 缺失默认值、类型错误拒绝、字段级写回保留未知字段与并发安全、`PUT /api/config` 后写回仍一致。
- [x] 015-A Linux 开发与嵌入构建、CTest（含 Native）；手工验证公开 HTTPS 成功、本机自签证书被拒绝、壳探测和停机不受环境代理影响。
- [x] 015-B Linux 开发与嵌入构建、CTest（含 Native）；回环集成测试覆盖脱敏日志、重试与回退、超时、取消和响应截断。
- [x] 015-C Linux 开发与嵌入构建（嵌入版临时启用 `BUILD_TESTING`）、CTest（含 Native）；Stub 与 Native daemon 冒烟覆盖配置读写、类型错误拒绝、ID 日志脱敏和正常停机。上报仅用模拟传输和本机回环，未连接设备或向真实第三方投递。
- [x] Windows 开发与嵌入构建，CTest 通过（`maaweb-tests`；`maaweb-native-tests` 因未设置 `MAAWEB_TEST_CORE_DIR` 跳过）。TLS 信任链验证（curl 8.24.0 Schannel）：公开有效证书 HTTPS（`example.com`、`penguin-stats.io`、`sha256.badssl.com`）成功；`wrong.host.badssl.com`、`untrusted-root.badssl.com`、`self-signed.badssl.com` 及本机自签/不受信 CA 签发/主机名不匹配证书被拒（curl 60）；`expired.badssl.com`、`revoked.badssl.com`、`no-common-name.badssl.com` 及本机过期证书被拒（curl 35/60）；失败摘要仅含 origin，不含路径。

## 非目标（后续另立项）

- 外部通知渠道实现、远程控制上报/WS 推送、作业评分、更新器/资源下载（复用 `HttpClient`/`HttpQueue`，不在本切片）。
- 队列持久化、断点续传、优先级/限速调度、多 worker 调优、代理配置页（`network.proxy`）。
- 第三方设置页 UI、`report_to_*`/id 注入任务参数的收敛（归 [013](../013-task-settings-linkage.md) S3）、前端 `report_failed` 渲染与 i18n 文案（后续前端切片）。
- 对上报 URL 做 host 白名单/隐私开关（当前信任本地 MaaCore 资源；需要时单独立项）。
