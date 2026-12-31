# 017 · 工具箱对齐计划（对标 MaaWpfGui）

> 基准：`MaaWpfGui/Views/UI/ToolboxView.xaml`、`ViewModels/UI/ToolboxViewModel.cs`、`Views/UserControl/Toolbox/*`、`ViewModels/UserControl/Toolbox/*`、`Services/StageManager.cs`、`Configuration/Single/Settings/{Peep,Gacha,MiniGame,Reclamation,Toolbox,OperBox}.cs`、`Models/TutorialChallenge/*`、`Models/MiniGameEntry.cs`。
> 现状：`front/src/routes/tools/` 已按 WPF 顺序提供 7 个子路由（`recruit/operbox/depot/gacha/peep/minigame/tutorial-challenge`），`depot` 和 `peep` 可用。Debug 提供公招、干员单次识别与只读材料、库存诊断。
> 关联：[backlog](003-backlog.md)、[任务队列 / 添加菜单范围](011-taskqueue-parity.md)、[全局客户端/第三方](013-task-settings-linkage.md)、[资源/关卡/活动数据](archive/014-resource-data-api.md)、[出站 HTTP](015-outbound-http-queue.md)、[Copilot / 干员数据](016-copilot-parity.md)、[全局设置 / 第三方 / 界面](018-global-settings-parity.md)。
> 性质：工具箱从「6 Tab 骨架 + 牛牛监控」扩展为对齐 WPF 当前 7 Tab 的独立计划；`003-backlog.md` 中工具箱条目并入本文。既有决策不变。

## WPF 当前形态（事实）

工具 Tab 顺序（`ToolboxView.xaml` 与 `ToolboxViewModel.ToolboxSelectedIndex`）：

1. **公招识别**（`Recruit.Recognition`）：调用公招计算任务（`Recruit` `times=0` 等参数），展示 tag 组合/干员/潜能结果，自动选择 3/4/5/6 星 Tag 设置、`AutoSettingTime` 写回任务、导出（`Recognition.Export` / `ExportTo`）。
2. **干员识别**（`OperBox`）：本地识别或一图流 OpenAPI 数据、有/未拥有列表、精二/技能专精/模组/头像模式、导出、上次同步时间、干员数据落盘（`OperBoxData.json`，供 Copilot 辅助编队）。
3. **仓库识别**（`Depot`）：仓库识别任务、物品清单/详情、导出、上次同步。
4. **牛牛抽卡**（`Gacha`）：免责声明同意、单抽/十连（纯前端展示/交互）、`GachaShowDisclaimerNoMore` 配置。
5. **牛牛监控**（`Peep`）：已落地；WPF 目标 FPS 配置项 `PeepTargetFps`；停止/离开不联动任务。
6. **牛杂**（`MiniGame`）：条目来自 `StageActivityV2.json` 的 `miniGame` 与 `StageManager` 内置常驻项（活动商店、绿/黄/红票商店、RA 商店、自动提升潜能、像素画、材料合成、SecretFront、StrongholdProtocol 卫戍协议、Reclamation 生息演算、活动小游戏等），按活动时间/分类/`MinimumRequired` 过滤；配置 `MiniGame`（卫戍协议赛季/模式/目标/局数、活动商店黑名单、黄票商店子选项）与 `Reclamation`（主题/模式/支援道具/制造轮数/商店购物）；多条小任务可经 `Custom` 的 `task_names` + `sequential` 按顺序执行。
7. **牛币（教程关卡）**（`Toolbox.TutorialChallenge.Title`，英文 `Newbie`）：前端交互式沙盒关卡（`TutorialChallengeLevels`：任务编排/定时/设置搜索等目标判定）、进度存档、通关获得牛牛币、牛牛币商城（交互式动态背景 Gaze / PallasGaze / PigGaze）；不依赖 core 执行。

## 优先级总表

| 优先级 | 主题 | 主要改动面 | 说明 |
| --- | --- | --- | --- |
| **P1** | 公共底座：7 Tab 路由与工具任务触发/结果链路 | 前端路由 + daemon 工具箱 API + WS + 配置 | 所有识别/小游戏页共用，先立契约再填页面 |
| **P1** | 公招识别 / 干员识别 / 仓库识别 | daemon + 前端 + 资源/第三方接口 | WPF 最常用工具箱页；干员数据同时服务 [016](016-copilot-parity.md) |
| **P2** | 牛杂 MiniGame 全量（含生息演算 / 卫戍协议 / 卫戍等） | daemon + 前端 + [014](archive/014-resource-data-api.md) 资源扩展 + 配置 schema | 依赖 `StageActivityV2.miniGame` 解析 |
| **P2** | 牛牛抽卡 / 牛牛监控配置对齐 | 前端为主 | 低复杂度补全 |
| **P3** | 教程关卡 + 牛牛币商城 + 交互式动态背景 | 前端 + 本地持久化 + [018](018-global-settings-parity.md) 背景设置 | 游戏化引导/彩蛋性质；需确认是否移植 |

## P1 · 公共底座与 API

- [x] **路由与布局** 已按 WPF 顺序补齐 7 个 Tab，`/tools/tutorial-challenge` 复用占位页。`/tools` 默认进入当前可用的 `/tools/peep`。窄屏支持横向滚动，直达、切换和窗口变窄时选中项自动入视区。见[架构说明](001-architecture.md)。
- [x] **工具箱任务触发契约**：`POST /api/tools/{recruit,operbox,depot}/start` 共用队列与 Copilot 的运行互斥、自动连接、停止和回滚。`GET /api/status` 的 `tool_type` 在连接阶段即可识别工具。公招采用 MaaCore 与 WPF 的 `confirm=[-1]` 计算模式，当前固定不选标签、不调时间。见 [001](001-architecture.md#工具箱一次性任务与识别结果)。
- [x] **结果回流**：WS `recruit`、`operbox`、`depot` 通知进度和保存状态，`GET /api/{recruit,operbox,depot}` 返回最近成功快照。按客户端及 core 模式隔离，队列干员和仓库识别同步更新，队列公招保留手动计算快照。干员数据按 WPF 本地格式写入 `OperBoxData.json`。公招、干员通过 Debug 验证，仓库使用正式页。
- [ ] **资源扩展**：结合[资源接口计划](archive/014-resource-data-api.md)，把 `StageActivityV2.json` 的 `miniGame` 解析/缓存纳入 `resources/` 模块（或由工具箱直接读取同一缓存文件，避免两条网络/缓存实现）；提供 `GET /api/resources/minigames`（分类、时间窗、`MinimumRequired`、图标/文案 key），同步资源接口计划与[架构说明](001-architecture.md)。
- [ ] **配置持久化**：按页拆配置域（`tools.peep.target_fps` 替代/兼容现有 localStorage；`tools.gacha`、`tools.minigame`、`tools.reclamation` 等），写入 `maaweb.json` 前更新 [001](001-architecture.md) schema 与校验。

**验收**：七个 Tab 路由可达且顺序对齐 WPF；任一工具箱任务提交时与队列页运行状态互斥/协作正确，日志与结果可回流；刷新页面后结果/配置回显；`miniGame` 数据来源有单一实现。

**触发与回流验证（2026-12-31）**：隔离 Stub + 无头 Chromium 覆盖三类启动、停止保留旧值、队列与 Copilot 互斥、自动公招隔离、队列干员同步、运行中刷新后停止、重启重连、客户端切换、中英文及窄屏。连续切换 Debug 识别面板 510 次后，再次识别仅触发一次快照回读。Native 使用 v6.24.0-beta.2 验证三类参数追加和清空，未操作设备。真机比对见下。

**Native 真机抽查（2026-12-31）**：Linux 官服，MaaFw / MaaLinuxControlUnit，开发库加载 MaaCore v6.24.0-beta.2。公招识别 5 个标签与画面一致，返回 9 组组合，时间和选中状态未变，未确认招募。干员识别保存 320 名，抽查 14 名姓名及等级均一致。仓库识别中途停止后重跑，保存 90 项，抽查 7 项数量均一致。重启后对比三个 GET 响应均与重启前一致。

## P1 · 公招识别 / 干员识别 / 仓库识别

- [ ] **公招识别（RecruitStartCalc）**：触发只计算不招募的 `Recruit` 任务（`times=0`、`confirm=[-1]`，见公共底座）；前端解析/渲染 tag 组合、星级、干员、潜能（对齐 WPF `UpdateRecruitResult`）；设置区含自动选择 3/4/5/6 星 Tag、`AutoSettingTime` 联动任务队列的 Recruit 条目；导出结果（文本/剪贴板，浏览器能力限制内）。
- [ ] **干员识别（OperBox）**：触发 `OperBox` 任务并解析结果；有/未拥有分组、等级/精英化/技能专精/模组展示、头像模式与名称语言（依赖 [013](013-task-settings-linkage.md)/[018](018-global-settings-parity.md) 本地化偏好）；导出；识别数据落盘 `OperBoxData.json`（schema 对齐 WPF：`source`/`syncTime`/`own_opers`/技能/模组等），供 `EnableOperBoxAssist` 判定。
- [ ] **干员数据外部来源**：接入 [018](018-global-settings-parity.md) 的第三方设置 `YituliuOpenApiToken` / `OperBoxUseYituliuApi`；通过 [015](015-outbound-http-queue.md) `HttpClient` 拉取一图流 OpenAPI 干员练度并落盘；提供「同步干员数据」动作与上次同步时间展示；本地识别/一图流来源切换与可用性提示。
- [x] **仓库识别（Depot）后端**：`POST /api/tools/depot/start` 共用自动连接、运行互斥和停止；`GET /api/depot` 与 WS `depot` 提供库存快照和识别进度，详见 [001](001-architecture.md#物品目录与仓库库存)。
- [x] **仓库识别正式页**：`/tools/depot` 提供识别与停止、上次同步、库存卡片、多语言搜索、详情和缺口试算。按 WPF 语义复制企鹅物流刷图规划或明日方舟工具箱 JSON、下载 Markdown 或 CSV。Debug 保留全量目录与只读库存诊断。真机比对归 [002](002-mvp.md)。
- [ ] **与队列任务的关系**：识别结果可一键回填/联动到 `Recruit` 设置、`Fight` 掉落目标库存、`OperProgress` 等，遵循「不自动修改队列，除非用户显式动作」；变更进入 dirty/保存流程。

**验收**：Stub 与 native 冒烟均可触发三类识别并显示结构化结果；干员数据来源切换后 `OperBoxData.json` 与同步时间正确；500 次以上重复打开/切换页面无事件串台与内存泄漏；导出的文本/JSON 与 WPF 语义一致（字段有差异时记入文档）。

**仓库正式页验证（2026-12-31）**：隔离 Stub + 无头 Chromium 验证启动、取消连接、停止保留旧库存、运行中刷新、离页继续、队列互斥与同步、客户端切换，以及 Debug 公招、干员和 Fight 目标库存回归。使用官服 90 项快照副本核对排序、数量、搜索后的全量导出、四种格式与手动复制，覆盖中英文、明暗主题和 320px 窄屏。连续 980 次重进仓库页后 DOM 节点与事件监听器计数稳定，识别成功只回读一次快照。Native v6.24.0-beta.2 只读验证 90 张图标和企鹅物流导出数量，模拟模板错误并验证 WS 重连恢复，未操作设备。

## P2 · 牛杂 MiniGame / 生息演算 / 卫戍协议

- [ ] **MiNiGame 条目模型**：合并 `StageActivityV2.miniGame` 动态条目与 `StageManager` 内置常驻条目；分类（当前活动/常驻/关联活动）、开放/过期、`MinimumRequired` 版本过滤（依赖 core 版本/资源版本解析）、Tip/说明区；活动切换后列表自动刷新。
- [ ] **配置域**（同步 [001](001-architecture.md)）：
  - `tools.minigame`：`event_shop_blacklist`（数据补充装置/理智药/龙门币/家具零件/其他）、`yellow_ticket_headhunting_permit`/`yellow_ticket_module_data_block`（单一黄票商店入口两项子选择）、`stronghold_protocol`（赛季/模式 badge|score/目标 3|6/局数）；
  - `tools.reclamation`：主题（Fire/Tales/RelaunchAnchor）、模式（Prosperity* / RA1/RA4/RA15）、`tool_to_craft`、`increment_mode`、`max_craft_count_per_round`、`clear_store`；
  - `SecretFront` 结局/活动选择、`AutoRaisePotential` 是否使用普通招募券（`MiniGameUseNormalToken`）、像素画/材料合成等参数按条目逐步补。
- [ ] **执行**：单条目 `MiniGame@...` 任务与多条 `Custom`（`task_names` + `sequential`，core 最新语义）顺序执行；任务日志/提示区运行中保持可滚动；停止走统一 `/api/stop`；与 [011](011-taskqueue-parity.md) 任务注册表字段同步，确认 `Custom` 的 `sequential`/`task_names` 透传/校验规则。
- [ ] **生息演算 / 卫戍协议独立表单**：按上面配置域生成对应 core `Reclamation`/`StrongholdProtocol` 任务参数；主题/赛季联动提示与版本约束；活动期提示文案。

**验收**：Stub 下动态/常驻条目、分类、过期过滤、配置保存回读正确；native 实机可跑至少一个活动商店/黄票商店/生息演算条目并看到日志；多条 Custom 顺序执行按配置顺序推进；旧配置缺字段可兼容。

## P2 · 牛牛抽卡 / 牛牛监控补全

- [ ] **牛牛监控**：目标 FPS 从 `localStorage` 平滑迁移/对齐到配置（保留旧键读取兼容）；自动连接/断线重试/离页停止行为回归；`GET /api/screenshot` 失败提示与已连接状态反馈完善。
- [ ] **牛牛抽卡**：免责声明弹窗与「不再提示」（`gacha_show_disclaimer_no_more` 配置）、单抽/十连前端演出或最小可用结果展示（若仅为彩蛋性本地功能，需在文档标明无 core 依赖）。

**验收**：刷新/重连后 FPS 与免责声明状态保留；监控离页/切 Tab 不停止任务、不断开连接（保持现有约束）；i18n 双语言齐全。

## P3 · 教程关卡 / 牛牛币商城（需确认是否移植）

- [ ] **范围决策**：WPF `TutorialChallenge` 是自成一体的交互式教程+游戏化商店（关卡沙盒判定、进度存档、牛牛币余额、动态背景商品、交互式背景渲染）。Web 形态需评估：保留/简化关卡清单与沙盒判定（纯前端状态模拟，复用任务表单组件）、牛牛币本地/配置持久化、商城与 [018](018-global-settings-parity.md) 背景/主题联动；若要完整移植需新增独立子计划与验收。
- [ ] 若确认不做：在 [003](003-backlog.md) 显式列为非目标/暂缓，避免 [001](001-architecture.md) 路由与 WPF 7 Tab 长期不一致。

**验收**：仅当立项后定义；最低要求为决定记录明确（做/不做）且路由与文档一致。

## 配置 / API 变更面（动工前同步 [001](001-architecture.md)）

- **REST/WS**：工具箱任务提交/停止/结果查询（复用或新增 `/api/tools/*`）、`GET /api/resources/minigames`（或 [014](archive/014-resource-data-api.md) 扩展）、干员数据同步触发；错误码 code 化并纳入前端 `error-message.ts`。
- **配置**：`tools.{peep,gacha,minigame,reclamation,operbox,depot}` 等域；`custom` 任务顺序参数；与 [018](018-global-settings-parity.md) 第三方设置、[014](archive/014-resource-data-api.md) 资源缓存、[016](016-copilot-parity.md) 干员数据共享同一事实来源。
- **测试**：daemon 侧工具箱任务编排/结果解析/资源过滤/配置校验补 doctest；前端以无头冒烟为主（遵循前端 MVP 不立测试的约定）。

## 非目标 / 有意取舍

- 沿用[任务队列的添加菜单范围](011-taskqueue-parity.md)：工具箱识别和小游戏任务仅可编辑队列中的已有条目。
- 不复制 WPF 的 WPF 专属文件对话框/剪贴板/窗口演示；导出与文件选择在浏览器降级为下载/文本复制/文本路径输入，desktop 后续可桥接（见 [004](004-connection-settings.md) C4）。
- 教程关的完整游戏化表现（动态背景等）属 P3 彩蛋，不阻塞识别三页与 MiniGame 主干。
- 模拟器/截图相关仍走 [004](004-connection-settings.md)/`/api/screenshot`，不在工具箱内重复造连接管理。
