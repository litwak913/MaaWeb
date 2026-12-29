# 015 · 出站 HTTP 与 HttpQueue（libcurl）

> 基准：`MaaWpfGui/Main/AsstProxy.cs`（`ProcReportRequest`）、`Services/Web/GameDataReportService.cs`、`Services/Web/HttpService.cs`、`Services/ExternalNotification/*`、`Services/RemoteControl/RemoteControlService.cs`、`Services/Web/YituliuApiService.cs`、`Helper/CopilotHelper.cs`；MaaCore `Task/ReportDataTask.cpp`、`Task/Fight/StageDropsTaskPlugin.cpp`、`Task/Miscellaneous/AutoRecruitTask.cpp`。
> 现状：`webui/src/bus/event_normalizer.cpp`（`ReportRequest` 为 `Unmapped`）、`webui/src/app/daemon_app.cpp`、`webui/src/tasks/task_registry.cpp`、`webui/include/config/config_store.h`、`webui/src/main/shell_target.cpp`（entry 侧 daemon 探测/停机当前用 `httplib::Client`）、`vcpkg.json`（无出站 HTTP 依赖）、`docs/plan/013-task-settings-linkage.md`（第三方全局设置）、`docs/plan/014-resource-data-api.md`（资源接口联网拉取）。
> 关联：`001-architecture.md`（模块、事件流、配置 schema）、`003-backlog.md`、`011-taskqueue-parity.md`、`013-task-settings-linkage.md`、`016-copilot-parity.md`、`017-toolbox-parity.md`、`018-global-settings-parity.md`（外部通知/远程控制/第三方 OpenAPI）、`019-daily-report.md`、`020-update-parity.md`（更新/资源下载）。
> 性质：出站 HTTP 基础设施计划（模块 `net/` + 队列 + 首个业务消费者 `ReportRequest`）。**本切片只做 daemon 侧**：`net/HttpClient`、`net/HttpQueue`、`ReportRequest` 接入、第三方 id 回写与测试；不实现通知渠道、远程控制、设置页 UI 与前端渲染。

## 结论与边界

- MaaWeb daemon 目前**没有任何出站 HTTP**，MaaCore 发出的 `ReportRequest`（企鹅物流 / 一图流）只落 `events.log`（`unmapped`）就被丢弃。这是功能缺口，需要补上。
- 出站 HTTP 分两层，职责不混：
  1. **`net::HttpClient`（传输层）**：同步一次请求，统一 UA、超时、TLS 校验、代理、响应大小限制、日志脱敏。**需要立即拿到响应**的调用（更新检查、MAA API、一图流 OpenAPI、作业拉取/评分等）直接用它，**不进队列**。
  2. **`net::HttpQueue`（副作用投递层）**：只服务“发出即不关心调用栈、允许失败重试”的请求：`ReportRequest` 上报、外部通知、远程控制状态上报。调用方 `enqueue` 立即返回，结果经回调/事件/日志反馈。
- **传输后端选定 libcurl**（见下），不使用 `cpp-httplib` client / OpenSSL：证书库、代理、重定向、超时、取消、跨平台行为都由 libcurl 统一，后续资源更新与网络接口复用同一传输层。[014](014-resource-data-api.md) 中「`cpp-httplib[openssl]`」的待决选项被本决策取代；[014](014-resource-data-api.md) 的联网拉取实现改经 `net::HttpClient`。
- 队列做**有界、内存态、尽力投递**；不做持久化、重放、优先级队列、限速调度。上报与通知丢一条可接受（与 WPF 行为一致），崩溃/停机丢失待发项是显式接受的非目标。
- 队列**不承载业务策略**：是否上报、跳过条件、回退域名列表、响应头回写都由调用方（report adapter / 通知模块）决定；队列只执行 `{方法, 目标列表, 头, 体, 重试策略}` 并回报结果。
- 所有出站 HTTP 必须经 `net/` 模块（写入 [001](001-architecture.md) 规则），禁止业务模块直接调 `curl_*` 或自带 HTTP 客户端。**entry 壳的 daemon 探测/停机请求也在此列**：`shell_target.cpp` 的 `probe_daemon` / `request_daemon_shutdown` 从 `httplib::Client` 迁到 `net::HttpClient`（libcurl）；`httplib` 仅保留入站服务端与测试用假服务端角色。

## 事实与 MaaWpfGui 对照

### MaaCore 的 `ReportRequest`（唯一现成上报源）

- MaaCore **不直接发 HTTP**：`ReportDataTask` 只拼好 `url / headers / body / subtask`，通过 `AsstMsg::ReportRequest`（30000）发给前端。事实来源：`src/MaaCore/Task/ReportDataTask.cpp`、`Common/AsstMsg.h`。
- 当前两种 subtask：
  - `ReportToPenguinStats`：关卡掉落（`StageDropsTaskPlugin`、`StageQueueMissionCompletedTaskPlugin`）、公招结果（`AutoRecruitTask`）。请求头含 `User-Agent`、`X-Penguin-Idempotency-Key`。
  - `ReportToYituliu`：关卡掉落、公招结果。一图流 body 内含 `uuid`（yituliu id）。
- URL 来自 MaaCore 读取的 `resource/config/general.json`（`penguin_report.url`、`yituliu_report.url`），MaaWeb 不改写，仅按域名规则追加备用目标。
- 是否产生上报由 core 任务参数 `report_to_penguin / report_to_yituliu` 决定；MaaWeb 目前把这两个开关与 id 作为逐任务 params 暴露（过渡态，[013](013-task-settings-linkage.md) 已规划收敛到全局第三方设置）。

### MaaWpfGui 的处理语义（`AsstProxy.ProcReportRequest` + `GameDataReportService`）

| 行为 | WPF 事实 | MaaWeb 计划 |
| --- | --- | --- |
| 前置跳过 | `ClientType == txwy` 跳过企鹅；`ConnectSettings.IsPCConnectConfig` 跳过企鹅与一图流 | 在 report adapter 中对 `game.client_type == "txwy"` 跳过企鹅；PC 连接模式预留判断（MaaWeb 尚无 PC 连接，条件恒假） |
| 重试 | 每域名最多 3 次，仅 5xx 重试，退避 3000ms × 1.5（固定退避，无抖动） | 队列默认每目标 3 次，仅 5xx / 429 / 网络错误重试，退避 3000ms × 1.5 + 抖动；4xx 终态 |
| 回退域名 | 企鹅失败后把 `https://penguin-stats.io` 依次替换为 `https://penguin-stats.cn`；一图流无备用 | 同上（目标列表 `[原始 url, 替换 host 后的 url]`）；一图流单目标 |
| 响应头回写 | 200 且响应含 `x-penguin-set-penguinid` 时，若 `PenguinId` 为空则写回 | 同语义：写回全局 `third_party.penguin_id`（仅当前为空时） |
| 失败提示 | 企鹅全部失败时任务日志加一条警告；一图流失败不提示 | 企鹅失败记 warning 日志并广播 `report_failed` 事件；一图流仅日志 |
| 日志 | 记录 url、headers、body（含敏感内容） | 只记录元信息（方法、host、status、耗时、尝试次数），**不落 body/头**（见日志脱敏） |
| 生命周期 | fire-and-forget，进程退出即丢 | 同：内存队列 + 停机有限排空 |

### 其它出站 HTTP（供后续复用同一层，本切片不实现）

| 场景 | 位置 | 接入方式 |
| --- | --- | --- |
| 外部通知（ServerChan / Telegram / Discord / DingTalk / Bark / Qmsg / Gotify / SMTP / 自定义 Webhook） | `Services/ExternalNotification/*` | 走 `HttpQueue`（计划见 [018](018-global-settings-parity.md) G3；SMTP 传输按需单独评估） |
| 远程控制状态上报 / 拉任务 | `Services/RemoteControl/RemoteControlService.cs` | 状态上报走队列；拉任务/WS 推送后续见 [018](018-global-settings-parity.md) G5 |
| 作业评分 / prts.plus 作业拉取 | `Helper/CopilotHelper.cs` | 评分/短请求 `HttpClient` 同步或按 [016](016-copilot-parity.md) 设计；详见 [016](016-copilot-parity.md) |
| MAA API / 更新检查 / 资源下载 / 一图流 OpenAPI / prts.plus 作业拉取 | `MaaApiService`、`MirrorChyanUpdateHelper`、`ResourceUpdater`、`YituliuApiService`、`CopilotHelper` | `HttpClient` 同步 / 下载（含 ETag 缓存由调用方处理）；更新/资源下载见 [020](020-update-parity.md)、工具箱/干员数据见 [017](017-toolbox-parity.md)/[018](018-global-settings-parity.md) |

### MaaWeb 当前状态

- 无 `net/` 模块；`vcpkg.json` 无出站 HTTP 依赖；`cpp-httplib` 未启用 TLS（仅服务端用途，保持不变）。
- **entry 的 daemon 探测也用了 `httplib` 客户端**：入口 `entry/src/main.cpp` 调 `webui::probe_daemon` / `request_daemon_shutdown`（实现在 `webui/src/main/shell_target.cpp`，链接在 `MaaWebUI` 内）：`GET /api/status` 判定 Running / Absent（`httplib::Error::Connection`）/ Unauthorized / Foreign / 503 等，以及 `POST /api/shutdown`。这是仓库内除测试外**唯一的 `httplib::Client` 使用点**；`entry/` 本身不直接依赖 httplib，签名与导出（`MAAWEB_UI_API`）不变，迁移只动 `shell_target.cpp` 内部实现。
- `ReportRequest` 在 `event_normalizer` 属映射表外 → `Unmapped`；`test_event_normalizer.cpp` / `test_event_bus.cpp` 以它作为 unmapped 样例。
- 配置只有 `listen / game / connection / task_queue / gui`（`make_skeleton`），无第三方设置块；`ConfigStore::apply` 是整份替换语义，无字段级更新接口。
- 尚无前端设置页消费第三方字段；任务参数里 `report_to_*` / `*_id` 在 `task_registry.cpp` 中仍是可编辑/透传字段。

## 设计

### 1. 模块与文件落点

```text
webui/include/net/
  http_client.h      # HttpRequest / HttpResponse / HttpTransport / CurlHttpClient
  http_queue.h       # HttpJob / HttpResult / HttpQueue
webui/src/net/
  http_client.cpp
  http_queue.cpp
webui/include/tasks/
  report_handler.h   # ReportRequest 策略 + 响应头回写 + 失败事件
webui/src/tasks/
  report_handler.cpp
webui/src/main/
  shell_target.cpp     # 改：daemon 探测/停机从 httplib::Client 迁到 net::HttpClient
webui/tests/
  test_http_client.cpp
  test_http_queue.cpp
  test_report_handler.cpp
  test_shell_target.cpp # 改：假 daemon 仍用 httplib::Server，客户端走 libcurl
```

- 依赖方向：`net` 只依赖 libcurl 与 spdlog/nlohmann，不感知 `config` / `bus` / `tasks`；`tasks/report_handler` 依赖 `net::HttpQueue`、`bus`、`config`；`app` 组合根装配并注入。头文件在 `include/`、实现镜像在 `src/`。
- `DaemonContext` 增 `net::HttpQueue*`（如需 HTTP 诊断端点）；本切片不新增 REST 端点。

### 2. `HttpClient`（libcurl 传输层）

```cpp
struct HttpRequest {
    std::string method = "POST";          // GET / POST / HEAD ...
    std::string url;
    std::vector<std::pair<std::string, std::string>> headers;
    std::string body;
    int connect_timeout_ms = 5000;
    int total_timeout_ms = 15000;
    std::size_t max_response_bytes = 256 * 1024;
    bool follow_redirects = false;        // POST 上报不跟随，避免语义变化
};

struct HttpResponse {
    bool transport_ok = false;            // curl 执行成功（含 HTTP 4xx/5xx，见 status）
    long status = 0;
    std::string body;                     // 截断到 max_response_bytes
    bool body_truncated = false;
    std::vector<std::pair<std::string, std::string>> headers; // 小写化，按需取
    int curl_code = 0;                    // CURLE_*
    std::string error;                    // 人读错误摘要（不含敏感 URL）
};

class HttpTransport {                     // 测试注入点
public:
    virtual ~HttpTransport() = default;
    virtual HttpResponse send(const HttpRequest& req, const CancelFlag& cancel) = 0;
};

class CurlHttpClient final : public HttpTransport {
    // 进程级 curl_global_init(CURL_GLOBAL_DEFAULT) 一次（std::call_once）；
    // 每 worker 复用一个 CURL* easy handle 或每次新建并复用到线程退出；
    // CURLOPT_NOSIGNAL=1（多线程安全）；
    // 默认 UA "MaaWeb/<version>"，调用方显式提供 UA 时以其为准（ReportRequest 自带 UA 原样透传）；
    // TLS 校验默认开启；CURLOPT_FOLLOWLOCATION 按请求；
    // CURLOPT_MAXFILESIZE_LARGE + 写回调计数双保险，超限截断；
    // CURLOPT_XFERINFOFUNCTION 检查 cancel（停机/超时取消）；
    // 代理走 libcurl 默认（环境变量 http_proxy/https_proxy/ALL_PROXY），后续再增配置项；
    // 不启用自动重试（重试由 HttpQueue 负责）。
};
```

- **libcurl 接入决策**：
  - `vcpkg.json` 增 `curl`；`webui/CMakeLists.txt` 用 `find_package(CURL CONFIG REQUIRED)` + `target_link_libraries(MaaWebUI PRIVATE CURL::libcurl)`（vcpkg 端口提供 `CURL::libcurl`），`webui/tests/CMakeLists.txt` 同步链接需要的目标。
  - TLS 后端用 vcpkg 各平台默认（Windows Schannel、Linux OpenSSL、macOS SecureTransport/LibreSSL 以 vcpkg 端口默认特性为准）；证书走系统库，不随包带 CA bundle。差异只在构建层，代码只依赖 libcurl API。
  - 新增依赖需在实施时同步 [000](000-overview.md) 决策记录与 [001](001-architecture.md) 依赖说明。发布体积增加属预期代价（替代原计划中的 OpenSSL 方案，且未来下载/更新复用）。
  - 不把 `curl_*` 暴露到 `net/` 之外；业务代码只见 `HttpRequest/HttpResponse`。

### 3. `HttpQueue`（副作用投递队列）

```cpp
struct RetryPolicy {
    int max_attempts_per_target = 3;      // 含首次
    int backoff_base_ms = 3000;
    double backoff_factor = 1.5;
    int backoff_max_ms = 30000;
    bool jitter = true;                   // ±20% 均匀抖动
    bool retry_on_429 = true;             // 尊重 Retry-After（上限 backoff_max_ms）
    bool fallback_on_client_error = false; // 4xx 是否继续尝试后续目标（企鹅域回退设为 true，对齐 WPF）
};

struct HttpJob {
    std::string source;                   // "report" / "notification" / ...（日志与统计用）
    std::string subtask;                  // 如 "ReportToPenguinStats"
    std::string method = "POST";
    std::vector<std::string> targets;     // 按序尝试；空/非 http(s) → 拒绝入队并告警
    std::vector<std::pair<std::string, std::string>> headers; // 原样透传，不改写
    std::string body;
    RetryPolicy retry;
    int connect_timeout_ms = 5000;
    int total_timeout_ms = 15000;
    std::size_t max_response_bytes = 16 * 1024;
    // 结果回调在队列 worker 线程调用：必须非阻塞；可空（结果只进日志/计数）
    std::function<void(const HttpJobResult&)> on_result;
};

struct HttpJobResult {
    std::string source;
    std::string subtask;
    bool ok = false;
    long status = 0;                      // 最后一次 HTTP 状态
    std::vector<std::pair<std::string, std::string>> response_headers; // 最后一次响应头（小写化）
    int attempts = 0;
    int target_index = -1;                // 命中的目标下标（成功时）
    std::string error;                    // 摘要（已脱敏）
};

class HttpQueue {
public:
    HttpQueue(HttpTransport& transport, QueueOptions opts); // capacity=64, workers=1
    ~HttpQueue();
    // 线程安全、非阻塞；队列满：丢弃最旧并记 warning（返回 false 表示拒绝/丢弃）
    bool enqueue(HttpJob job);
    // 停机：置停机位 → 停止接收 → 在途任务最多排空 drain_budget_ms（默认 2s）→ 取消剩余并 join
    void stop(std::chrono::milliseconds drain_budget = std::chrono::milliseconds(2000));
    // 只读快照（可选诊断/测试）：queued/in_flight/succeeded/failed/dropped 计数
    QueueStats stats() const;
};
```

语义细节：

- **成功判定**：`200 <= status < 300` 且 `transport_ok`。response body 不参与判定。
- **重试判定**：`transport_ok == false`（网络错误 / 超时 / TLS 失败）或 `status >= 500` 或 `429` 可重试；其余 4xx 终态；`Retry-After`（秒或 HTTP-date）优先于退避计算，但不超过 `backoff_max_ms`。重试使用**同一份 body 与 headers**（含 core 给的 `X-Penguin-Idempotency-Key`），不重新生成。
- **目标回退**：当前目标用尽重试后（或因 4xx 终态且 `fallback_on_client_error=true`）切下一个目标，其重试计数重新开始；全部失败 → 终态失败并回调。
- **并发模型**：默认 1 个 worker 线程，保证上报顺序与串行、不并发压第三方；`workers` 为可配选项（默认 1，当前不暴露配置）。`enqueue` 只入队，永不在调用线程做网络 I/O。
- **背压**：容量默认 64；满时丢最旧任务（记 warning + dropped 计数）；停机后 `enqueue` 返回 false 并 debug 日志。
- **停机**：`DaemonApp` 固定停机顺序中在“core 停止 + 事件总线排空（不再产生新 ReportRequest）”之后调用 `HttpQueue::stop()`，再停 bus/http_server；在途任务有限排空，超时由 cancel 中断 easy handle，未开始任务丢弃并汇总日志。
- **不持久化**：进程退出/崩溃丢失未发任务。
- **响应头保留**：只保留最后一次请求的响应头（小写键名）供回调读取；不保存 body。

### 4. 日志脱敏规则（强制）

- 请求日志只含：`source/subtask`、方法、`scheme://host`、路径（最多前 64 字符）、尝试序号、目标序号、HTTP 状态或 curl 错误码、耗时。
- **不记录**完整 URL 查询串（可能含 token）、不记录 `Authorization` / `Cookie` / 自定义头、不记录请求体与响应体。
- 失败摘要 `error` 用 curl 错误名/短文本 + host，不含原始 URL；`events.log` 同样遵守（`ReportRequest` 的内部事件只落 `subtask/url_host` 摘要，不落 body/headers）。
- 后续通知渠道的 webhook/token URL 同样受此规则保护。

### 5. `ReportRequest` 接入（report adapter）

- **事件路由**：给 `bus::NormalizeKind` 增 `Internal`（归一化成功、仅分发给监听者、**不广播 WS**）；`EventNormalizer` 把 `ReportRequest` 归一化为内部事件 `type = "report.request"`，payload `{ts, subtask, url, headers, body}`；`EventBus` 对 `Internal` 只调用监听者，`events.log` 仅记 `{type:"report.request", data:{subtask, url_host}}`（脱敏）。现有 `test_event_normalizer` / `test_event_bus` 里把 `ReportRequest` 当 unmapped 样例的断言改为 unmapped 用其它真实 msg（如 `InternalError`），并新增 `report.request` 断言。
- **report adapter**（`tasks/report_handler`，在 `bus.start()` 前注册为总线监听者）收到 `report.request` 后（drain 线程内，必须非阻塞）：
  1. 校验：`subtask` 必须是 `ReportToPenguinStats` / `ReportToYituliu`，否则 debug 忽略；`url` 必须是 http/https 绝对 URL 且 body 非空，否则 warning 忽略；`headers` 只接受字符串值。
  2. 前置策略：
     - `ReportToPenguinStats` 且全局 `game.client_type == "txwy"` → 跳过并 info 日志（对齐 WPF；跳过时不上报、不广播失败）。
     - PC 连接模式判断预留钩子（当前无 PC 连接，恒 false）；条件成立时企鹅与一图流都跳过。
  3. 构造 `HttpJob`：
     - `targets`：`ReportToPenguinStats` 且 URL 以 `https://penguin-stats.io` 开头 → `[原 URL, https://penguin-stats.cn + 原路径与查询]`；否则 `[原 URL]`。
     - `retry.fallback_on_client_error = true`（企鹅，对齐 WPF 的域名回退）；一图流 `false`。
     - `on_result`：
       - 成功：若 `subtask == ReportToPenguinStats` 且响应头 `x-penguin-set-penguinid` 非空，且当前 `third_party.penguin_id` 为空 → 调用 `ConfigStore` 字段级更新写回（见下）。
       - 失败：企鹅 → warning 日志 + 发布 `report_failed` 事件（见下）；一图流 → 仅 warning 日志（对齐 WPF「一图流失败不提示」）。
  4. `HttpQueue::enqueue(job)`（非阻塞）。
- **配置写回**：`ConfigStore` 增窄接口（在锁内读改写 + 同款 `.bak` + 原子写，保留未知字段）：

  ```cpp
  // 仅当 third_party.<key> 为空字符串时写入 value；返回是否实际修改。
  // 未知/非法配置保持原样；写盘失败只记 error 日志、不更新内存。
  bool update_third_party_id_if_empty(std::string_view key, std::string value);
  ```

  实现可抽成通用 `mutate(std::function<void(nlohmann::json&)>)` + 专用封装；`PUT /api/config` 并发语义不变（同一 mutex 串行）。写回失败不影响上报成功结果。
- **失败事件**：`report_failed` 为新增 WS 事件类型（`{ts, subtask, host, attempts, status?, error?}`，可靠帧但非状态类；前端暂不渲染，后续日志卡片/提示按 `Web.Report.*` 文案接入）。写入 [001](001-architecture.md) 事件清单；若实施时不想扩 WS 契约，可退化为仅 daemon 日志（待决事项 4）。

### 6. 配置 schema 增补（最小集，衔接 [013](013-task-settings-linkage.md)）

`config/maaweb.json` 新增可选块（缺失时按默认值读，不强制写盘迁移）：

```jsonc
"third_party": {
  "report_to_penguin": true,   // WPF ThirdParty.ReportToPenguin 默认 true
  "penguin_id": "",
  "report_to_yituliu": true,   // WPF ThirdParty.ReportToYituliu 默认 true
  "yituliu_id": ""
}
```

- 本切片只使用 `penguin_id` 写回；`report_to_*` 与 `yituliu_id` 的读取/注入任务参数（Fight/Recruit）与设置页 UI 归 [013](013-task-settings-linkage.md) S3 后续，落地前任务逐任务 `report_*` 字段保留为过渡真相源。
- 读取辅助函数放 `config/config_store`：`doc_third_party_penguin_id(doc)`、`doc_third_party_bool(doc, key, default)`；`PUT /api/config` 校验：`third_party` 若存在须为对象，各字段类型错误拒绝（`400 config_third_party_invalid`），未知字段透传；`make_skeleton()` 加入默认块。
- ID 不得进日志。

### 7. entry daemon 探测/停机迁移到 `HttpClient`（`shell_target.cpp`）

- 现状：`webui/src/main/shell_target.cpp` 直接 `#include <httplib.h>`，用 `httplib::Client` 调 `GET /api/status`（探测）与 `POST /api/shutdown`（优雅停机）；`test_shell_target.cpp` 用 `httplib::Server` 起假 daemon。入口 `entry/src/main.cpp` 只调 `webui::*` 导出函数，不含 HTTP 代码。
- 迁移：`probe_daemon` / `request_daemon_shutdown` 内部改用 `net::HttpClient`（同步请求，不进队列）：
  - 用 `url_host(target.probe_host)` 与 `target.listen.port` 拼装 `http://host:port`（IPv6 带方括号）；`Authorization: Bearer <token>` 头按现有 `auth_headers` 逻辑仅在 token 非空时附带。
  - 超时：`connect_timeout_ms = total_timeout_ms = max(timeout_ms, 1)`（与现状「连接/读/写都按同一值」的探测语义对齐；本地回环无害）。不跟随重定向；响应体上限默认（256 KB 足够 `/api/status`）。
  - 错误分类：libcurl 的 `CURLE_COULDNT_CONNECT`（连接被拒/无服务）→ `DaemonProbeKind::Absent`（沿用现文案）；其余传输错误 → `Failed`，detail 用 `curl_easy_strerror` 类短文本，不含 URL/头；HTTP 401/403 → Unauthorized；200 校验 JSON 字段（同现状）；503 等保持现有分类；`POST /api/shutdown` 失败文案同现状。
  - 不做重试/回退：探测是短超时同步调用，由 entry 的等待循环负责重试；停机请求保持单次。
  - `shell_target.cpp` 成为 `net::HttpClient` 的另一消费者，删除其 `httplib.h` 引用；`MaaWebUI` 仍 `PRIVATE` 链接 `CURL::libcurl`，entry 无需改链接，也不需要导出 `net/` 头文件给 entry。
- 测试：[test_shell_target.cpp](../../webui/tests/test_shell_target.cpp) 已覆盖端口关闭时探测为 `Absent`、停机请求失败。迁移时保留 `httplib::Server` 假 daemon，客户端换成 libcurl 后复跑现有断言。
- 迁移完成后仓库内 `httplib::Client` 使用清零；`cpp-httplib` 继续作为入站服务端与测试服务端依赖保留（用途写入 [001](001-architecture.md) 依赖说明）。

### 8. 构建与装配

- `vcpkg.json`：增加 `"curl"`。
- `webui/CMakeLists.txt`：加入 `src/net/http_client.cpp`、`src/net/http_queue.cpp`、`src/tasks/report_handler.cpp`；链接 `CURL::libcurl`；`webui/src/main/shell_target.cpp` 去掉 `httplib.h` 改用 `net::HttpClient`（`httplib::httplib` 仍为 `HttpServer` 保留）；`webui/tests/CMakeLists.txt` 加入新测试文件。
- `DaemonApp::Impl` 持有 `CurlHttpClient`、`HttpQueue`、`ReportHandler`；声明顺序/析构顺序保证先停 core 再停队列；`event_bus->add_listener` 注册 report handler（必须在 `bus.start()` 前）；`ReportHandler` 通过 `ConfigStore` 写回、通过总线发布 `report_failed`。
- 失败路径：`curl_global_init` 失败 → 启动时 warning 并禁用上报（队列拒绝入队），**不拒启 daemon**（上报非核心功能）。

## 待决事项（动工前确认）

1. **`third_party` 配置块是否本切片落**：
   - **A（推荐）**：落最小字段（上表）+ 字段级写回接口；任务参数注入与设置页留给 [013](013-task-settings-linkage.md) S3。
   - **B**：先不写配置，收到的 penguin id 只记日志（回写能力延迟到 [013](013-task-settings-linkage.md)，功能缺口仍在）。
2. **`ReportRequest` 事件路由**：
   - **A（推荐）**：`NormalizeKind::Internal` + 内部事件 `report.request`（仅监听者，不广播 WS），旧 unmapped 测试改用其它 msg。
   - **B**：`EventBus` 增 raw msg 级监听钩子（不进归一化）；改动小但绕过归一化层约定。
3. **失败可见性**：WS 新增 `report_failed` 事件（A，推荐，前端后续消费）还是仅 daemon 日志（B）。
4. **libcurl 链接形态**：沿用仓库现有 vcpkg 动态/静态 triplet 配置即可，不单独选型；若发布构建出现体积或 DLL 分发问题，实施时记录到 [001](001-architecture.md) 依赖说明。

## 实施步骤

- [ ] 确认待决事项 1–3；同步 `000-overview.md`（D23：出站 HTTP 统一走 `net/`，传输用 libcurl；同步替代 [014](014-resource-data-api.md) 的 httplib OpenSSL 选项）与 `001-architecture.md`（模块、事件、配置、依赖）。
- [ ] `vcpkg.json` 增 `curl`，CMake 接线；`curl_global_init` 生命周期封装在 `CurlHttpClient`。
- [ ] 实现 `net/http_client`：请求/响应结构、超时、响应截断、TLS 校验、取消回调、脱敏日志；可注入 `HttpTransport`。
- [ ] 迁移 `shell_target.cpp` 的 `probe_daemon` / `request_daemon_shutdown` 到 `net::HttpClient`（entry 探测/停机走 libcurl），保持错误分类与文案；`test_shell_target.cpp` 通过。
- [ ] 实现 `net/http_queue`：有界队列、单 worker、重试/退避/`Retry-After`/目标回退、结果回调、`stop()` 有限排空与取消、计数统计。
- [ ] 配置：`third_party` schema 校验/默认骨架/读取辅助/`update_third_party_id_if_empty`；`test_config.cpp` 补用例。
- [ ] 事件：`NormalizeKind::Internal` + `ReportRequest` 归一化 + `EventBus` 内部分发 + 脱敏 events.log；更新 `test_event_normalizer.cpp` / `test_event_bus.cpp`。
- [ ] 实现 `tasks/report_handler`：前置策略、目标列表、回调里的 penguin id 回写、失败日志与 `report_failed` 事件。
- [ ] `DaemonApp` 装配与停机顺序；错误路径降级（curl 初始化失败禁上报不拒启）。
- [ ] 测试与冒烟：doctest + 本机 `httplib::Server` 临时端口做真实传输集成测试（重试/回退/超时/取消/响应截断），不访问外网；Stub core 下手工验证一次假上报（可临时注入）或仅靠集成测试覆盖。
- [ ] 文档收尾：[001](001-architecture.md)（模块/依赖/事件/配置）、[003](003-backlog.md)（外部通知/远程控制条目注明复用 HttpQueue）、[013](013-task-settings-linkage.md)（第三方设置落地边界）、[014](014-resource-data-api.md)（联网实现改经 `HttpClient`）。

## 测试清单

- [ ] `HttpClient`：方法/头/体透传；UA 默认与显式覆盖；2xx/3xx/4xx/5xx 状态返回；超时；连接失败；`max_response_bytes` 截断标记；不跟随重定向；取消中断；脱敏日志不含 body/头/查询串。
- [ ] entry 探测/停机（`test_shell_target.cpp`）：连接被拒 → `Absent`；401/403 → `Unauthorized`；200 合法 JSON → `Running`（版本/模式解析）；非 MaaWeb JSON → `Foreign`；503 分类；超时 → `Failed`；`POST /api/shutdown` 带 Bearer 头且单次调用；现有断言全量通过。
- [ ] `HttpQueue` 重试：5xx 重试至上限；4xx 不重试；429 尊重 `Retry-After`（含上限）；网络错误重试；退避序列可注入时钟/缩短基数；重试复用同一 body/headers（幂等键不变）。
- [ ] 目标回退：主目标耗尽后切备用；`fallback_on_client_error=true` 时 4xx 也回退、false 时直接终态；成功记录命中的目标下标与响应头。
- [ ] 队列边界：容量满丢最旧并计数；停机后入队拒绝；`stop()` 排空在途、取消超时任务、丢弃未开始任务、不泄漏线程；空/非法 URL 入队拒绝。
- [ ] report handler：txwy 跳过企鹅；未知 subtask 忽略；空 body/url 忽略；企鹅目标列表含备用域且 4xx 回退；一图流单目标且失败无事件；`x-penguin-set-penguinid` 仅在 `penguin_id` 为空时写回、已有值不覆盖；写盘失败不影响成功结果；回调不阻塞（只做配置写回/发布事件）。
- [ ] 事件：`ReportRequest` → `report.request` 仅监听者可见、不广播 WS、events.log 无 body/headers；unmapped 样例改用其它 msg。
- [ ] 配置：`third_party` 缺失默认值、类型错误拒绝、字段级写回保留未知字段与并发安全、`PUT /api/config` 后写回仍一致。
- [ ] 构建：三平台（至少 Linux 实测 + 现有 CI）链接 libcurl 成功，TLS 握手正常（本机/公开 HTTPS 手工冒烟一次）；`ctest` 全绿。

## 非目标（后续另立项）

- 外部通知渠道实现、远程控制上报/WS 推送、作业评分、更新器/资源下载（复用 `HttpClient`/`HttpQueue`，不在本切片）。
- 队列持久化、断点续传、优先级/限速调度、多 worker 调优、代理配置页（`network.proxy`）。
- 第三方设置页 UI、`report_to_*`/id 注入任务参数的收敛（归 [013](013-task-settings-linkage.md) S3）、前端 `report_failed` 渲染与 i18n 文案（后续前端切片）。
- 对上报 URL 做 host 白名单/隐私开关（当前信任本地 MaaCore 资源；需要时单独立项）。
