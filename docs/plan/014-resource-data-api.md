# 014 · 资源/数据接口（一）：关卡清单、今日开放状态与活动到期

> 基准：`MaaWpfGui/Services/StageManager.cs`、`Models/StageInfo.cs`、`Models/StageActivityInfo.cs`、`Models/MaaApi/SideStoryActivity.cs`、`Extensions/DateTimeExtension.cs`、`Services/Web/MaaApiService.cs`、`ViewModels/UserControl/TaskQueue/FightTaskUserControlModel.cs`；本地资源样本 `resource/stages.json`、`resource/item_index.json`。
> 现状：`front/src/lib/tasks/param-schema.ts`（硬编码 `STAGE_GROUPS`）、`front/src/lib/components/tasks/param-stage-field.svelte`、`webui/src/app/daemon_boot.cpp`（`core_probe.dir` 可定位 `resource/`）、`webui/include/config/config_store.h`（`doc_client_type` 单一客户端类型读取口）。
> 关联：`011-taskqueue-parity.md`（P2.0 资源/数据接口、P2.3 Fight 关卡选择器）、`017-toolbox-parity.md`（工具箱/小游戏资源依赖）、`003-backlog.md`（Fight.stage 随资源热更）、`001-architecture.md`（REST API / core 装载 / front 结构）、`013-task-settings-linkage.md`（全局客户端类型）。
> 性质：资源/数据接口系列第一片（关卡 + 活动）。**本切片只做 daemon 数据接口、测试与文档**；前端接入（替换 `STAGE_GROUPS`、隐藏不可用开关、今日开放 Tip 等）归 P2.3。动工前先确认「待决事项」，落地时同步 [001](001-architecture.md) 契约。
> 进度（2026-12-30，部分落地）：本地 `stages.json` 解析/缓存与常驻骨架已完成，`GET /api/resources/stages` 可用（正式契约见 [001](001-architecture.md#关卡目录与本地元数据)）：返回 19 个常驻项（含 `hidden:true` 的 `OF-1`/`OF-F3`）及 `stage_id/ap_cost` 补全，支持 `open/closed_today` 状态、鹰历 04:00 星期与客户端时区换算；模块内已附 WPF `GetApCost` 口径的 `ap_cost_for` 与旧顶关映射纯函数 `migrate_legacy_resource_stage`。待决事项 **2（列表范围）** 已确认按推荐（常驻骨架 + 后续活动关，`stages.json` 只做元数据补全），**3（端点命名）** 已确认 `GET /api/resources/stages`。待决事项 **1（联网拉取）** 与 **4（活动缓存路径）** 留待下一切片：当前活动段固定 `available:false`、`activities:[]`、`resource_collection:null`，`StageActivityV2` 解析/下载/缓存、SideStory 合并及 `open_days` 与 `resourceCollection` 联动尚未实现。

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
- 不做资源更新器（[002](002-mvp.md)/[003](003-backlog.md) 已有决策），不实现自动下载/解压资源包；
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

## 待决事项（动工前确认）

1. **活动数据是否联网拉取？**
   - **A（推荐，对齐 WPF）**：daemon 主动拉取 `StageActivityV2.json`，ETag + 磁盘缓存 + 主备域名；出站传输统一走 [015](015-outbound-http-queue.md) 的 `net::CurlHttpClient`（libcurl），并实测各平台 HTTPS 证书链。引入出站依赖需在 [001](001-architecture.md)/[003](003-backlog.md) 记录数据源事实。
   - **B**：首版不引入联网与 OpenSSL，只读取本地已有的 `cache/gui/StageActivityV2.json`（缺文件时活动数据不可用，仅返回常驻关卡）；联网刷新另行立项。
   - **C**：前端直接 fetch MAA API（不推荐：破坏 daemon 单一数据源，远程/手机客户端各自联网且无共享缓存）。
2. **关卡列表范围**
   - **推荐**：按 WPF 同款「常驻骨架 + 当前/未过期 SideStory 活动关」产出 `stages`；`resource/stages.json` 只用于 `stage_id/ap_cost/精确代号` 等元数据补全与资源热更，不把历史关卡全部放进选择器（旧活动关无法可靠判定过期，会污染下拉并误报开放）。
   - 备选：接口同时返回 `catalog`（全量 `stages.json` 精简项），供自定义关卡校验/未来材料掉落关联；首版可暂不做。
3. **关卡端点命名**：沿用 `resources/` 模块，确认是否使用 `GET /api/resources/stages`。
4. **临时产物**：接口读取 `cache/gui/StageActivityV2.json` 还是另设 `<data>/cache/resource_data/StageActivityV2.json`（建议与 WPF 和 MaaCore 的 `cache/` 目录结构一致，便于手工放缓存）。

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
    "source": "network",               // network | cache | none
    "fetched_at": 1766690000000,       // 可空
    "stale": false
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
- 已过期 SideStory 关卡仍返回并标 `status: "expired"`，由前端按 WPF 语义过滤/提示；隐藏项保留 `hidden: true`，避免前端硬编码常量。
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

## 活动数据缓存与刷新

- 路径：`<data_dir>/cache/gui/StageActivityV2.json`（与 WPF `PathsHelper.CacheDir + "gui/StageActivityV2.json"` 一致；待决事项 4 确认）。
- 读取：内存缓存 + 磁盘 JSON；解析失败保留上一份有效内存数据（若已有）并告警，不覆盖磁盘。
- 刷新策略（推荐，若选待决事项 A）：
  - 缓存缺失或超过 TTL（建议 12h）或跨鹰历日时刷新；存在缓存时 GET 先返回旧数据并后台刷新，不阻塞；
  - 首次无缓存：允许一次短超时（约 3–5s）同步拉取以让首屏就有活动数据；超时/失败返回无活动数据并留待后台/下次请求重试；
  - 带 `If-None-Match`（ETag）；304 只更新时间戳；主域名失败切备用域名；请求/响应体限制大小（防止异常响应）；
  - 仅当解析为合法对象后原子写盘（tmp + rename，参照配置写盘约定），不写半截文件；
  - 刷新在独立 worker/jthread 中执行，由 `DaemonApp` 生命周期管理并在停机时 join；并发请求只触发一次刷新（原子标志/互斥）。
- 不对 `stages.json` 做联网更新；仅随本地资源包变化。~~按文件 mtime/size 失效缓存即可~~（2026-12-30 修正：zip 解压可能保留原 mtime，对齐 WPF `StageApCostHelper` 同时监控 `version.json` 与 `stages.json` 指纹，已随本地解析切片落地）。

## 代码落点

- 新增 `webui/include/resources/stage_catalog.h`、`webui/src/resources/stage_catalog.cpp`：
  - 常驻骨架表（对齐 WPF `AddPermanentStages`：value、label/tip key、分组、开放星期、隐藏、resourceCollection 关联）；
  - `stages.json` 读取与 mtime 缓存（`stage_id/ap_cost` 补全，可选 drop 透传）；
  - 活动数据解析与 `StageActivityV2` 结构；
  - `build_stage_snapshot(now_ms, client_type, ...)` 纯逻辑；解析后数据与时间可注入，便于单测。
- 新增 `webui/src/resources/activity_source.cpp`（若选 A）：HTTPS 拉取、ETag、主备切换、原子缓存写盘、TTL/跨日刷新线程；不依赖 `http` 模块。刷新线程需要读取响应正文，直接调用 [015](015-outbound-http-queue.md) 的 `net::HttpTransport` / `CurlHttpClient`，不进 `HttpQueue`。
- 在 `HttpServerConfig` 增加 `get_resource_stages` 钩子，注册 `GET /api/resources/stages`，与已有资源接口一起由 `bind_resources_api` 绑定。
- `webui/include/app/daemon_context.h` / `daemon_app.cpp`：`DaemonApp` 持有 `resources::StageCatalog`（及刷新器），构造时注入 `resource_dir = core_probe.found ? core_probe.dir / "resource" : empty` 与 `cache_dir = data_dir / "cache" / "gui"`，读取当前 `game.client_type`（请求时读取配置，客户端类型切换后下一次请求生效）；停机顺序加入刷新器停止。
- `webui/CMakeLists.txt` 加入新源文件；若选 A，出站依赖按 [015](015-outbound-http-queue.md) 加 `curl`（不再给 `cpp-httplib` 启 `openssl`）。
- 前端不在本切片改动；后续 P2.3 新增 `front/src/lib/api/resources.svelte.ts`（或并入 tasks store）消费本端点。

## 实施步骤

- [ ] 确认待决事项（数据源方案 A/B、列表范围、命名、缓存路径）。
- [ ] 写 `webui/include/resources/stage_catalog.h` + 纯状态计算/合并逻辑与常驻骨架表。
- [ ] 实现 `stages.json` 读取/mtime 缓存与活动 JSON 解析（含客户端分节、时区换算、容错）。
- [ ] 按选定方案实现活动数据源：本地缓存读取，或 HTTPS 拉取 + ETag + 原子写盘 + 后台刷新。
- [ ] 由 `DaemonApp` 装配 `HttpServerConfig::get_resource_stages`，暴露 `GET /api/resources/stages`。
- [ ] 补 doctest 并本地 `ctest` + HTTP 冒烟（Stub/无资源目录、有真实 resource 目录、有缓存/无缓存）。
- [ ] 同步文档：`001-architecture.md`（模块、端点、数据源/缓存、依赖变更）、`011-taskqueue-parity.md` P2.0（勾选/标注接口已落地）、`003-backlog.md`（必要说明）；若选 A 在 [001](001-architecture.md)/[003](003-backlog.md) 记录出站数据源。

## 测试清单

- [ ] 活动解析：样例 `StageActivityV2` 的 `TimeZone` 时间换算、`open/upcoming/expired` 边界（等于 start/expire 时）。
- [ ] 客户端映射：`Bilibili → Official` 分节；各客户端时区与鹰历 04:00 换日（跨日前后 `day_of_week` 正确变化）。
- [ ] 状态计算：SideStory 进行/未开始/过期；`resourceCollection` 开放时资源/芯片本每天开放、过期后按 `open_days` 回落；常驻关始终开放；隐藏项标记。
- [ ] 资源联动：`stages.json` 缺失/损坏降级常驻骨架；文件 mtime/size 变化后刷新元数据；无编号资源关归一化（`CE`/`LS` 等）与旧代号 `CE-6` 等兼容映射/迁移。
- [ ] 缓存容错：活动缓存损坏不崩溃且保留旧内存数据；无效活动条目被跳过；响应无 5xx。
- [ ] HTTP：`GET /api/resources/stages` 返回结构/字段类型正确；鉴权沿用；`curl` 冒烟记录在实施记录。

## 后续资源接口（同族，按需另立项）

- [已落地] `GET /api/resources/items`、`GET /api/resources/items/{id}/icon` 与独立的 `GET /api/depot`（2026-12-30）：物品元数据按 ID 关联库存，P2.3 掉落目标、P3 仓库维护可复用，契约见 [001](001-architecture.md#物品目录与仓库库存)。
- [已落地] `GET /api/resources/recruit-tags`（公招 Tag 词典，2026-12-29）：`DaemonApp` 持有 `RecruitTagCatalog`，由 `bind_resources_api` 绑定。契约见 [001 REST 表](001-architecture.md)。
- [已落地] `GET /api/resources/operators`、`GET /api/resources/operators/{id}/avatar`（2026-12-30）：`OperatorCatalog` 读取本地 `battle_data.json` 与 `template/avatar/`，Debug 页可测试。P2.2 Fiammetta / P3 Roguelike、OperProgress 可复用，契约见 [001](001-architecture.md#干员目录与头像)。
- `GET /api/resources/minigames`（`StageActivityV2.miniGame` 动态条目 + 内置常驻条目，[017](017-toolbox-parity.md) 工具箱/牛杂依赖；需含分类/开放过期/`MinimumRequired`）；
- 编队、基建方案文件、主题列表等（P2.2/P2.4/P3）。

以上共用 `/api/resources/*` 命名空间与 `resources/` 模块，后续切片分别补 [001](001-architecture.md) 契约与数据来源说明。`StageActivityV2` 的解析、缓存与失败回落应保持单一实现，供 `stages` 与 `minigames` 共用（见 [017](017-toolbox-parity.md)）。复用 `DaemonApp` 已为公招词典计算的 `resource_dir`（`core_probe.found ? core_probe.dir / "resource" : 空`）。
