# 014 · 资源/数据接口（一）：关卡清单、今日开放状态与活动到期

> 归档状态：本切片（关卡 + 活动 daemon 接口、测试与文档）已于 2026-12-30 完成，归档保留为实施记录。现行 API 契约见 [001](../001-architecture.md)；前端关卡选择器接入归 [011](../011-taskqueue-parity.md) P2.3，`minigames` 接口归 [017](../017-toolbox-parity.md)，Windows 验证见 [015](015-outbound-http-queue.md)，macOS 待验项见 [003](../003-backlog.md#平台与分发)。

> 基准：`MaaWpfGui/Services/StageManager.cs`、`Models/StageInfo.cs`、`Models/StageActivityInfo.cs`、`Models/MaaApi/SideStoryActivity.cs`、`Extensions/DateTimeExtension.cs`、`Services/Web/MaaApiService.cs`、`ViewModels/UserControl/TaskQueue/FightTaskUserControlModel.cs`；本地资源样本 `resource/stages.json`、`resource/item_index.json`。
> 现状：`front/src/lib/tasks/param-schema.ts`（硬编码 `STAGE_GROUPS`）、`front/src/lib/components/tasks/param-stage-field.svelte`、`webui/src/app/daemon_boot.cpp`（`core_probe.dir` 可定位 `resource/`）、`webui/include/config/config_store.h`（`doc_client_type` 单一客户端类型读取口）。
> 关联：`011-taskqueue-parity.md`（P2.0 资源/数据接口、P2.3 Fight 关卡选择器）、`017-toolbox-parity.md`（工具箱/小游戏资源依赖）、`003-backlog.md`（Fight.stage 随资源热更）、`001-architecture.md`（REST API / core 装载 / front 结构）、`013-task-settings-linkage.md`（全局客户端类型）。
> 性质：资源/数据接口系列第一片（关卡 + 活动）。**本切片只做 daemon 数据接口、测试与文档**；前端接入（替换 `STAGE_GROUPS`、隐藏不可用开关、今日开放 Tip 等）归 P2.3。动工前先确认「待决事项」，落地时同步 [001](../001-architecture.md) 契约。
> 进度（2026-12-30，本切片 daemon + 测试已全部落地）：`GET /api/resources/stages`（正式契约见 [001](../001-architecture.md#关卡目录与活动数据)）现返回 19 个常驻骨架项 + API 顺序的 SideStory 活动关，包含 `open/closed_today/upcoming/expired` 状态、`resource_collection`、`activities` 和 `activity_data`。4 项待决事项均已确认（方案 A 联网、常驻骨架 + 活动关列表、`/api/resources/stages` 端点、`cache/gui/StageActivityV2.json` 缓存）。联网经 `resources/activity_source` 直接调用 `net::HttpTransport`（libcurl）拉取 `api.maa.plus` / `api2.maa.plus` 的 `StageActivityV2.json`，支持 ETag/304、TTL 12h 与跨鹰历 04:00 日界刷新、后台单 worker 单飞、首载 4s 共享预算、60s 失败冷却与磁盘/内存缓存回落；`MinimumRequired` 与 `miniGame` 原始字段在解析模型中保留供 017 复用。前端替换 `STAGE_GROUPS` 归 P2.3，尚未在本切片改动。

## 范围与非目标

本切片目标：

- 新增 `GET /api/resources/stages`，为前端提供：
  - 关卡清单（常驻 + 活动关卡）及选择器所需的元数据；
  - 今日开放 / 关闭 / 未开始 / 已过期状态；
  - 资源全开放活动（`resourceCollection`）、SideStory 活动列表与到期时间；
  - 数据来源/新鲜度信息，供前端降级展示。
- 沿用公招 Tag 词典的资源模块和 `/api/resources/*` 命名空间，后续可扩展材料、干员、编队等接口。
- `Fight.stage` 仍是字符串字段，不改 `GET/PUT /api/tasks` 契约与配置 schema。

非目标（本切片不做）：

- 不重写前端关卡选择器与 Tip 区（P2.3，后续消费本 API）；
- 不做材料清单/图标、仓库库存、公招 Tag、干员列表、编队/基建方案/主题列表（P2.0 后续切片）；
- 不做资源更新器（[002](../002-mvp.md)/[003](../003-backlog.md) 已有决策），不实现自动下载/解压资源包；
- 不移植 `StageActivityV2.json` 里的 `miniGame` 条目——本切片不实现，但由 `017-toolbox-parity.md` 作为后续切片消费：需复用本切片的 `StageActivityV2` 解析/缓存/`MinimumRequired` 字段能力，新增 `GET /api/resources/minigames`（或等价接口），不得另建第二套下载与缓存实现；
- 不移植 WPF `MinimumRequired` 低版本提示文案的完整逻辑（首版按客户端返回全部活动阶段；若 core 版本解析能力就绪再补）；
- 不做 `HideUnavailableStage` / 备选关卡 / 每周排班 / 临期药等 UI 与任务参数行为（属 P2.3）。

## 事实与 MaaWpfGui 对照

### 数据源事实

- `resource/stages.json`：字段为 `code / stageId / apCost / dropInfos`，**没有**开放星期、活动时间段、分组、显示文案或隐藏标记；其中混有大量历史活动关，且部分常用关（`Annihilation`、`H-12-4` 等）不在表内。适合作为精确关卡元数据/热更来源，不适合直接作为完整下拉清单。
- 常驻关卡（含资源本/芯片本开放星期）在 MaaWpfGui 中硬编码于 `StageManager.AddPermanentStages`：
  - 主线精选：`1-7`、`R8-11`、`12-17-HARD`；
  - 资源本：`CE`（Tue/Thu/Sat/Sun）、`AP`（Mon/Thu/Sat/Sun）、`CA`（Tue/Wed/Fri/Sun）、`SK`（Mon/Wed/Fri/Sat）、`LS`（每天）；**最新 WPF 语义：常规资源关使用无编号 `CE/LS/CA/AP/SK` 表示自动最高可代理关**，旧 `CE-6`/`LS-6`/`CA-5`/`AP-5`/`SK-5` 由 `ResourceStageMigrationConverter`/`NormalizeStage` 迁移/归一化（接口按新值返回，前端 P2.3 同步处理）；
  - 芯片本：`PR-A-1/2`（Mon/Thu/Fri/Sun）、`PR-B-1/2`（Mon/Tue/Fri/Sat）、`PR-C-1/2`（Wed/Thu/Sat/Sun）、`PR-D-1/2`（Tue/Wed/Sat/Sun）；
  - `Annihilation`；隐藏项 `OF-1`、`OF-F3`；
  - 空值 `""` 为「当前/上次」占位，不进入接口。
- 活动/关卡时效来自 MAA API：`https://api.maa.plus/MaaAssistantArknights/api/gui/StageActivityV2.json`（备用 `https://api2.maa.plus/MaaAssistantArknights/api/gui/StageActivityV2.json`）：
  - 顶层按客户端分节：`Official / YoStarJP / YoStarKR / YoStarEN / txwy`（`Bilibili` 复用 `Official`）；
  - `resourceCollection`：资源全开放活动（`Tip/UtcStartTime/UtcExpireTime/TimeZone`）；
  - `sideStoryStage`：按活动分组，组内有 `Activity`（`StageName/Tip/UtcStartTime/UtcExpireTime/TimeZone`）与 `Stages[{Display, Value, Drop}]`；
  - 字段名虽写 `Utc*`，实际是 `TimeZone` 小时偏移的本地时间，格式 `yyyy/MM/dd HH:mm:ss`，解析时需 `DateTimeOffset(本地时间, TimeZone)` 再转 epoch；
  - WPF 把响应按 ETag 缓存到 `cache/gui/StageActivityV2.json`（`MaaApiService`），主/备域名均失败时可回落旧缓存。
- 时区与换日（`DateTimeExtension.ToYjDateTime`）：`Official/Bilibili/txwy = UTC+8`、`YoStarEN = UTC-7`、`YoStarJP/YoStarKR = UTC+9`；鹰历每天 **04:00** 换日，开放星期与“今日”均按该时区/换日计算。

### MaaWpfGui 状态判定（对齐语义）

- 活动状态：`BeingOpen = now > start && now < expire`（WPF 中 `NotOpenYet => now <= start`，`IsExpired => now >= expire`）；`open / upcoming / expired`。
- 关卡 `IsStageOpen(dayOfWeek)`：
  - 存在活动且活动进行中 → 开放；
  - 活动已过期且不是 `resourceCollection` → 关闭（过期）；
  - `resourceCollection` 已过期（或未开放）→ 继续按自身 `OpenDaysOfWeek` 判定；`resourceCollection` 进行中 → 资源/芯片本每天开放；
  - 无开放星期限制的常驻关 → 始终开放。
- 选择器列表 `GetStageList()`：排除 `IsHidden` 与已过期且非 `resourceCollection` 的关卡；当前选中但已不在列表中的关卡由前端补回并标不可用（`RefreshStageList`）。
- `resourceCollection` 进行中会显示 `｢Tip｣ 剩余 N 天`；SideStory 进行中显示 `｢StageName｣ 剩余 N 天`；`Fight` 的临期药活动判断（剩余不足 2 天）与 Tip 区也消费同一份活动信息。

### MaaWeb 当前状态

- 前端 `STAGE_GROUPS` 硬编码常用关卡；无开放状态、活动信息、资源热更。
- `webui/{include,src}/resources/` 已有 `RecruitTagCatalog`、`OperatorCatalog` 和 `ItemCatalog`，提供本地公招词典、干员目录与头像、物品目录与图标。关卡目录与活动数据下载待实现，出站请求方案见 [015](015-outbound-http-queue.md)。
- `game.client_type` 已是全局单一事实来源，`config::doc_client_type` 可直接读取；`core_probe.dir` 在 `daemon_boot` 中已定位，可派生 `resource/` 目录（即使 `--skip-core`，只要探测命中目录也可用于只读数据）。

## 待决事项（已于 2026-12-30 全部确认）

1. **活动数据是否联网拉取？——已选 A**
   - **A（推荐，对齐 WPF，已落地）**：daemon 主动拉取 `StageActivityV2.json`，ETag + 磁盘缓存 + 主备域名；出站传输统一走 [015](015-outbound-http-queue.md) 的 `net::CurlHttpClient`（libcurl），Linux HTTPS 证书链已实测，Windows/macOS 证书链随 015 平台验证待做。数据源事实已记录到 [001](../001-architecture.md)/[003](../003-backlog.md)。
   - **B**：首版不引入联网与 OpenSSL，只读取本地已有的 `cache/gui/StageActivityV2.json`（缺文件时活动数据不可用，仅返回常驻关卡）；联网刷新另行立项。
   - **C**：前端直接 fetch MAA API（不推荐：破坏 daemon 单一数据源，远程/手机客户端各自联网且无共享缓存）。
2. **关卡列表范围**
   - **推荐**：按 WPF 同款「常驻骨架 + 当前/未过期 SideStory 活动关」产出 `stages`；`resource/stages.json` 只用于 `stage_id/ap_cost/精确代号` 等元数据补全与资源热更，不把历史关卡全部放进选择器（旧活动关无法可靠判定过期，会污染下拉并误报开放）。
   - 备选：接口同时返回 `catalog`（全量 `stages.json` 精简项），供自定义关卡校验/未来材料掉落关联；首版可暂不做。
3. **关卡端点命名**：沿用 `resources/` 模块，确认是否使用 `GET /api/resources/stages`。
4. **临时产物——已确认 `<data_dir>/cache/gui/StageActivityV2.json`**：与 WPF 主缓存路径一致，便于手工拷入 WPF 缓存；不另设 `.api2` 正文，主备共享同一正文缓存，另用 `StageActivityV2.meta.json` sidecar 按 URL 记录 ETag 与 `fetched_at`（避免污染 WPF 全局 `cache/etag.json`）。

## API 契约（草稿）

`GET /api/resources/stages`（鉴权沿用现有 `/api` 规则；无请求参数）

```jsonc
{
  "now": 1766700000000,                // daemon 当前时间 epoch ms
  "client_type": "Official",           // 生效的全局客户端类型
  "server": "CN",                      // 由 client_type 派生（CN/US/JP/KR/ZH_TW）
  "day_of_week": 6,                    // ISO 1..7（1=Mon），按鹰历 04:00 换日
  "activity_data": {
    "available": true,
    "source": "network",               // network(本进程 200 新正文) | cache(磁盘/304/失败沿用旧正文) | none
    "fetched_at": 1766690000000,       // 最近一次成功 200 或 304 校验时间；手工缓存未校验前取 sidecar/文件 mtime，可空
    "stale": false                     // 距 fetched_at 超过 12h 或按当前客户端时区跨过鹰历 04:00 日界
  },
  "resource_collection": {             // 无该节/null → null
    "tip": "资源收集",
    "start_at": 0,
    "expire_at": 0,
    "status": "open"                   // open | upcoming | expired
  },
  "activities": [
    {
      "id": "SSReopen",                // sideStoryStage 分组 key
      "stage_name": "未许之地",
      "tip": "SideStory「未许之地」复刻",
      "start_at": 0,
      "expire_at": 0,
      "status": "open"                 // open | upcoming | expired
    }
  ],
  "stages": [
    {
      "value": "CE",                   // 写入 Fight.stage 的值
      "display": "CE",                 // 数据侧显示名（活动关用 API Display，常驻关可用 value）
      "label_key": "TaskQueue.Stage.CE", // 可空；有 key 时前端走 i18n
      "group": "resource",             // main | resource | chip | annihilation | side_story
      "stage_id": null,                // 来自 stages.json；无则 null（如通用 CE）
      "ap_cost": null,                 // 来自 stages.json；无则 null
      "open_days": [2, 4, 6, 7],       // ISO 星期；空数组/null = 每天开放
      "activity_id": null,             // 关联活动分组 key；resourceCollection 用 null + resource_collection
      "status": "open",                // open | closed_today | upcoming | expired
      "hidden": false,                 // true 时前端默认不展示（OF-1/OF-F3）
      "tip_key": "TaskQueue.Stage.CE.Tip", // 可空（WPF `.Tip` 键）
      "drop": null                     // 活动关的 Drop 原始值；可空
    }
  ]
}
```

约定：

- 时间统一用 epoch ms；`now` 仅作为计算基准与前端倒计时参考，前端可用本地时钟继续倒数。
- `stages` 数组顺序即前端展示顺序：常驻骨架在前（按 group：main → resource → chip → annihilation），活动关追加在后（按 API 顺序）。
- 已过期 SideStory 关卡仍返回并标 `status: "expired"`，`activities` 也保留 `upcoming/open/expired` 全部有效活动组，由前端按 WPF 语义过滤/提示；隐藏项保留 `hidden: true`，避免前端硬编码常量。
- `ordered_json` 解析后落入有序 `vector`，`activities` 与活动关追加顺序严格保持 API 原分组顺序（不受默认 `std::map` 字典序影响）；相同 `value`（含撞常驻代号）按顺序保留首条。
- `resource_collection` 仅联动常驻骨架中 `group` 为 `resource` / `chip` 的项：其 `status == "open"` 时这些项 `status = "open"`，`upcoming/expired/null` 均回落各自 `open_days`；主线、剿灭与常驻隐藏项不关联 `resource_collection`。
- 活动关同样按 `stages.json` 补 `stage_id/ap_cost`（无编号 `CE` 规则不适用活动代号）；`MinimumRequired`（关级缺失回落组级，兼容 `minimumRequired`）保留在内部解析模型但本切片不过滤，017 可复用 `StageActivityDocument` 中的该字段与 `mini_game` 原始节点。
- 活动 `Tip/StageName` 为 API 数据原文（语言随客户端数据分节），daemon 不翻译；常驻项的文案由前端 `label_key/tip_key` 走 i18n。
- 不因缺少资源目录、无缓存或联网失败返回 5xx：无活动数据时 `activity_data.available = false`、`activities = []`、`resource_collection = null`，仍返回常驻关卡；失败细节只写 daemon 日志。
- 无新增入参错误码；契约表新增端点行即可。

## 状态计算规则

以 `now_ms`、`client_type` 得到的服务器时区/YJ 日星期 `W` 为输入，纯函数计算：

1. 解析 `StageActivityV2` 选中分支（`Bilibili` → `Official`）：
   - 解析活动时间：`UtcStartTime/UtcExpireTime` + `TimeZone`（分钟级精度，日期格式非法/缺失的记录跳过并告警，不使整个响应失败）；
   - `status = now <= start ? "upcoming" : (now >= expire ? "expired" : "open")`（与 WPF 边界一致，测试固定口径）。
2. 合并常驻骨架与活动分组 `Stages`：
   - 常驻骨架项带 `open_days`，资源/芯片项关联 `resource_collection` 语义；活动项带 `activity_id` 与 `activity.stage_name/expire_at`。
3. 计算关卡 `status`：
   - 活动关：`activity.status` 为 `upcoming → upcoming`、`expired → expired`、`open → open`；
   - 常驻项：若 `resource_collection` 存在且 `open` → `open`；否则若 `open_days` 非空且 `W ∉ open_days` → `closed_today`；否则 `open`；
   - 无活动、无开放星期的常驻关 → `open`。
4. 过期 ResourceCollection 不影响资源/芯片本的星期规则（回落到第 3 步的 `open_days`）。

## 活动数据缓存与刷新（已实现）

- 正文路径：`<data_dir>/cache/gui/StageActivityV2.json`（原始响应字节原子写入，保留分组键顺序；POSIX 0600、无 `.bak`）。sidecar：`<data_dir>/cache/gui/StageActivityV2.meta.json`，存 `{fetched_at, body_size, hash(FNV-1a 64 hex), etags: {url: etag}}`。读盘时仅当 `body_size/hash` 与正文匹配才采用 sidecar 的 ETag 与 `fetched_at`，否则忽略旧 ETag、`fetched_at` 回落到文件 mtime，保证手工替换/拷入 WPF 缓存安全。
- 读取：内存保存全量 5 个客户端分节解析结果（`shared_ptr<const StageActivityDocument>`），`client_type` 热切换立即切分节而不重新联网；`Bilibili` 映射 `Official` 分节。损坏磁盘文件或解析失败时保留已有有效内存数据并告警，不覆盖磁盘；网络刷新失败但内存/磁盘仍有旧数据时沿用旧数据（`source:"cache"`）。
- 联网参数与策略：
  - 直接调用 `net::HttpTransport::send`（生产注入 `net::CurlHttpClient`），不进 `HttpQueue`；`GET`、`Accept: application/json`、默认环境代理、关闭自动重定向、TLS 证书与主机名验证开启；后台 `connect_timeout_ms=2000`、`total_timeout_ms=5000`，响应体上限 1 MiB（`body_truncated` 一律拒绝）。libcurl 初始化失败时传空 transport，仅读本地缓存不联网。
  - 无有效缓存时的首次 `GET` 做一次同步拉取（默认 4s 跨主备共享总预算；主失败后用剩余预算试备用）；并发冷启动调用经 mutex/CV 合并等待同一次在途请求。成功后立即返回 `source:"network"`。
  - 已有有效缓存但超过 12h TTL 或跨当前客户端鹰历 04:00 日界（比较鹰历日序号而非星期几）：GET 立即返回旧数据（`stale:true`），非阻塞唤醒后台 worker 刷新；并发请求以 `in_flight` 单飞标志去重。若 worker 尚未启动（仅测试直调场景），`get()` 不会自行创建线程。
  - 刷新失败后进入 60s 冷却（`next_retry_after_ms`），冷却内后续 GET 立即返回旧数据/空活动数据且不反复触发请求；冷却过后下一次 GET 再排入后台刷新（或显式 `refresh_once()` 立即执行一次）。
  - 条件请求：对每个候选 URL 携带其自身 ETag 对应的 `If-None-Match`。200 必须满足 `transport_ok && !body_truncated` 且根为对象并至少含一个已知客户端对象分节（拒绝错误 JSON 覆盖好缓存）；逐组/逐条容错跳过非法时间（严格 `yyyy/MM/dd HH:mm:ss`、合法日历日期、`TimeZone` 整数 `-14..14`）并告警。304 仅当内存已有有效正文时视为成功，更新 `fetched_at`、`stale` 和 sidecar 而不重写正文（`source:"cache"`）；无正文的孤立 304 自动对该 URL 补发一次无条件 GET 自愈。正文写盘失败时内存数据仍生效且不写新 sidecar（下次启动因 hash 不符安全忽略旧 ETag）。
  - 生命周期：`StageActivitySource` 持有单个 `std::jthread` worker 与共享 `std::stop_source`，`DaemonApp` 负责 `start()`，并在 `http_server->stop()` 之后、`stop()`/析构时 `stop_source.request_stop()` 中断在途 curl 请求并 join worker。全部失败与解析告警日志均不落响应正文或敏感头值。
- 不对 `stages.json` 做联网更新；仅随本地资源包变化。~~按文件 mtime/size 失效缓存即可~~（2026-12-30 修正：zip 解压可能保留原 mtime，对齐 WPF `StageApCostHelper` 同时监控 `version.json` 与 `stages.json` 指纹，已随本地解析切片落地）。

## 代码落点

- 新增 `webui/include/resources/stage_catalog.h`、`webui/src/resources/stage_catalog.cpp`（前序切片已建骨架，本切片扩展）：
  - 常驻骨架表（对齐 WPF `AddPermanentStages`：value、label/tip key、分组、开放星期、隐藏、resourceCollection 关联）；
  - `stages.json` 读取与 `version.json` + mtime 指纹缓存（`stage_id/ap_cost` 补全）；
  - 注入 `StageActivitySource*`（非拥有指针），在 `snapshot()` 中合并 `resource_collection`、`activities` 与有序活动关；时间与数据源可注入，便于单测；另导出 `client_utc_offset_hours` / `yj_day_index` 供跨鹰历日判断复用。
- 新增 `webui/include/resources/activity_source.h`、`webui/src/resources/activity_source.cpp`：承载 `StageActivityV2` 全客户端分节解析模型（`MinimumRequired`、`mini_game` 原始节点）、`parse_stage_activity` 纯函数、`StageActivitySource`（HTTPS 拉取、ETag/304、主备切换、sidecar 校验、原子字节写盘、TTL/跨鹰历日 stale 判定与单 worker 刷新线程）。不依赖 `http` 模块，出站直接调用 [015](015-outbound-http-queue.md) 的 `net::HttpTransport` / `CurlHttpClient`，不进 `HttpQueue`。
- `HttpServerConfig.get_resource_stages` 与 `GET /api/resources/stages` 沿用前序切片接线，`bind_resources_api` 无需改签名；扩展的是 `StageCatalog::snapshot()` 返回内容。
- `webui/src/app/daemon_app.cpp`：`DaemonApp::Impl` 持有 `activity_source` 与 `stage_catalog`（声明在 `http_client` 之后、`http_server` 之前，保证析构顺序安全）；注入 `cache_dir = data_dir / "cache" / "gui"`，在 `curl_available` 时注入 `&http_client` 并 `activity_source->start()`，否则仅本地缓存；`stop()` 在停入站 HTTP 后首先 `activity_source->stop()`。
- `webui/CMakeLists.txt` 加入 `src/resources/activity_source.cpp`；curl 依赖在 015 已接入 `MaaWebUIInternal`，本切片无新增第三方依赖。
- 前端不在本切片改动；后续 P2.3 新增 `front/src/lib/api/resources.svelte.ts`（或并入 tasks store）消费本端点。

## 实施步骤

- [x] 确认待决事项（数据源方案 A、常驻骨架 + 活动关列表、`GET /api/resources/stages`、缓存路径 `cache/gui/StageActivityV2.json`）。
- [x] 写 `webui/include/resources/stage_catalog.h` + 纯状态计算/合并逻辑与常驻骨架表。
- [x] 实现 `stages.json` 读取/指纹缓存与活动 JSON 解析（含客户端分节、时区换算、容错）。
- [x] 实现活动数据源：本地缓存读取 + HTTPS 拉取 + ETag/304 + sidecar + 原子写盘 + 后台刷新。
- [x] 由 `DaemonApp` 装配并管理生命周期，`GET /api/resources/stages` 输出完整活动契约。
- [x] 补 doctest 并本地 `ctest`（含 Native）+ HTTP 冒烟（见下方实施记录）。
- [x] 同步文档：`001-architecture.md`、`011-taskqueue-parity.md` P2.0、`003-backlog.md` 出站数据源说明。

## 测试清单

- [x] 活动解析：样例 `StageActivityV2` 的 `TimeZone` 时间换算、`open/upcoming/expired` 边界（等于 start/expire 时）。
- [x] 客户端映射：`Bilibili → Official` 分节；各客户端时区与鹰历 04:00 换日（跨日前后 `day_of_week` 与 `yj_day_index` 正确变化）；`client_type` 切换复用内存文档不重新联网。
- [x] 状态计算：SideStory 进行/未开始/过期；`resourceCollection` 开放时资源/芯片本每天开放、过期/未开放后按 `open_days` 回落；常驻主线/剿灭不受 `resourceCollection` 影响；隐藏项标记。
- [x] 资源联动：`stages.json` 缺失/损坏降级常驻骨架；`version.json` 与 mtime 指纹刷新元数据；活动关 `stage_id/ap_cost/drop` 补全与重复 `value` 去重；无编号资源关归一化与旧代号迁移。
- [x] 缓存容错：活动缓存损坏不崩溃且保留旧内存/磁盘数据；sidecar hash/size 防 ETag 错配；无效时间/分组/超限正文被跳过；孤立 304 自愈；写盘失败内存仍可用；响应无 5xx。
- [x] 联网与并发：ETag `If-None-Match`、304 只更新时间戳、主备回退、错误 JSON/截断不写缓存、4s 冷启动共享预算、60s 失败冷却、跨鹰历日 stale、并发冷启动单飞、慢后台刷新不阻塞 GET、停机 `stop_token` 取消传输并 join；真实 `CurlHttpClient` 仅对 `127.0.0.1` 回环测试。
- [x] HTTP：`GET /api/resources/stages` 返回结构/字段类型正确；鉴权沿用。

### 实施与验证记录（2026-12-30）

- 开发构建与嵌入构建均通过：`cmake --build build`、`cmake --build build-embed`。
- `ctest --test-dir build`：默认套件通过；`MAAWEB_TEST_CORE_DIR=/home/free/maarepl ctest --test-dir build`（`maaweb-native-tests`）通过。未设该环境变量时 native 套件按约定 Skipped。
- 真实公网 HTTPS + Stub daemon 冒烟（二进制复制到临时目录避免污染 `build/entry/`）：`./MaaWeb --no-gui --skip-core --listen 127.0.0.1:19527` 首次 `GET /api/resources/stages` 约 0.87s 拉取线上 `StageActivityV2.json` 成功，返回 200、`available:true, source:"network"`、`activities` 2 组、关卡 27 项并落盘正文与 sidecar；随后 `POST /api/shutdown` 返回 202、进程退出码 0。
- 断网（`HTTPS_PROXY` 指向不可达回环端口）冒烟：已有磁盘缓存时返回 200 `available:true, source:"cache"`；人为损坏磁盘缓存时返回 200 `available:false, source:"none"`、19 个常驻关、`activities:[]`、`resource_collection:null`，停机正常。
- 非回环鉴权冒烟：`--listen 0.0.0.0:<port> --token <token>` 下经本机非回环 IPv4 访问，无 token 返回 401，带 `Authorization: Bearer <token>` 返回 200。
- CTest 内所有出站请求均用假 `HttpTransport` 或 `127.0.0.1` 回环 `httplib::Server`，不访问外网。Windows/macOS 构建与真实 TLS 信任链验证仍随 [015](015-outbound-http-queue.md) 待做项跟踪。

## 后续资源接口（同族，按需另立项）

- [已落地] `GET /api/resources/items`、`GET /api/resources/items/{id}/icon` 与独立的 `GET /api/depot`（2026-12-30）：物品元数据按 ID 关联库存，P2.3 掉落目标、P3 仓库维护可复用，契约见 [001](../001-architecture.md#物品目录与仓库库存)。
- [已落地] `GET /api/resources/recruit-tags`（公招 Tag 词典，2026-12-29）：`DaemonApp` 持有 `RecruitTagCatalog`，由 `bind_resources_api` 绑定。契约见 [001 REST 表](../001-architecture.md)。
- [已落地] `GET /api/resources/operators`、`GET /api/resources/operators/{id}/avatar`（2026-12-30）：`OperatorCatalog` 读取本地 `battle_data.json` 与 `template/avatar/`，Debug 页可测试。P2.2 Fiammetta / P3 Roguelike、OperProgress 可复用，契约见 [001](../001-architecture.md#干员目录与头像)。
- `GET /api/resources/minigames`（`StageActivityV2.miniGame` 动态条目 + 内置常驻条目，[017](../017-toolbox-parity.md) 工具箱/牛杂依赖；契约与实现计划见 [023](../023-resource-data-api-parity.md)）；
- 基建方案文件、肉鸽主题与开局候选聚合见 [023](../023-resource-data-api-parity.md)。编队编号和 SwitchTheme 主题名经审计不需要列表接口。

以上共用 `/api/resources/*` 命名空间与 `resources/` 模块，后续切片分别补 [001](../001-architecture.md) 契约与数据来源说明。`StageActivityV2` 的解析、缓存与失败回落应保持单一实现，供 `stages` 与 `minigames` 共用（见 [017](../017-toolbox-parity.md)）。复用 `DaemonApp` 已为公招词典计算的 `resource_dir`（`core_probe.found ? core_probe.dir / "resource" : 空`）。
