# 013 · 一键长草任务配置与设置页联动收敛

> 基准：`MaaWpfGui/Views/UserControl/TaskQueue/*.xaml`、`ViewModels/UserControl/TaskQueue/*.cs`、`Models/AsstTasks/*.cs`、`ViewModels/UserControl/Settings/GameSettingsUserControlModel.cs`、`ViewModels/UI/SettingsViewModel.cs`。
> 现状：`webui/src/tasks/task_registry.cpp`、`webui/src/tasks/connect_request.cpp`、`webui/src/http/http_api_config.cpp`、`front/src/lib/tasks/param-schema.ts`、`front/src/lib/api/connect.svelte.ts`。
> 关联：`004-connection-settings.md`（连接设置页）、`011-taskqueue-parity.md`（P2.4 StartUp / 表单完整度）、`018-global-settings-parity.md`（全局设置/第三方扩展/运行时）、`001-architecture.md`（配置 schema / API 契约）、`003-backlog.md`。
> 进度：S1、S2 已落地。S3–S4 涉及 API 或配置变更时先同步 [001](001-architecture.md)。

## 结论与边界

WPF 一键长草与设置页的联动分三类，MaaWeb 不能按「任务页上出现过什么」整体照搬：

1. **页面直接复用设置页状态**：只有开始唤醒把整套连接表单和部分游戏设置放在任务面板里。
2. **序列化时注入/依赖全局设置**：其它任务面板没有对应控件，但提交参数时读取客户端类型、服务器、第三方上报配置等。
3. **仅影响展示或候选数据**：客户端类型、界面语言影响可选干员/主题标记/关卡开放状态/名称本地化，不进入任务参数。

收敛原则：

- **单一事实来源**：连接、全局游戏客户端类型、第三方上报配置只保存一份，归设置页/daemon 配置；任务参数只存任务自身配置。
- **派生值由 daemon 注入**：服务器类型、任务参数里的 `client_type`、客户端专属黑名单等在执行侧按全局设置生成，不暴露为逐任务可编辑字段，也不只靠前端隐藏。
- **任务自身选项留在 params**：开始唤醒的账号切换、账号名、是否启动客户端等不影响其它任务的配置可继续放任务条目。
- **不在任务页复制连接表单**：MaaWeb 继续走「连接设置页保存 → Start 自动连接」路径（M3.5 已落地）。
- **MaaWeb 未注册的 WPF 任务不纳入本轮**：`DepotMaintain` / `UserDataUpdate` 等只记录影响，不提前实现。

非目标：本文不移植 WPF 界面个性化设置（卡片日志、悬浮按钮、引导、Overlay 等；分级规划见 [018](018-global-settings-parity.md) P3，Overlay 仍按 [003](003-backlog.md) P2）；不为客户端类型引入逐任务覆盖；不因本次收敛重写第三方服务能力（一图流 OpenAPI/干员辅助归 [018](018-global-settings-parity.md) G4）。

## WPF 联动清单

### 开始唤醒 · 直接绑定设置页

| 选项 | WPF 来源 | 作用范围 | 说明 |
| --- | --- | --- | --- |
| 连接配置 `ConnectConfig` | `ConnectSettings` | 全局连接 | 含 General / 各模拟器 / PC 等 |
| 自动检测连接、一直自动检测 | `ConnectSettings` | 全局连接 | StartUp 面板内嵌连接页控件 |
| adb 路径、连接地址及历史 | `ConnectSettings` | 全局连接 | 同上 |
| 触控模式 | `ConnectSettings` | 全局连接 | 同上 |
| 模拟器 extras（MuMu / LDPlayer / ModAVD 等） | `ConnectSettings.ExtraConfig` | 全局连接 | 同上 |
| PC 连接字段 | `ConnectSettings` | 全局连接 | 截图/鼠标/键盘等方式，随 `ConnectConfig == PC` 显隐 |
| 客户端类型 `ClientType` | `GameSettings` | 全局游戏客户端 | 同时决定 core 资源组、连接实例选项、登录客户端和派生服务器 |
| 启动客户端 `StartGame` | `GameSettings` | 仅开始唤醒消费 | PC 连接模式下强制为 false |
| 账号切换、账号名 | `StartUpTask` 任务自身配置 | 仅开始唤醒 | **不是**设置页项；仅当非 PC 连接且客户端为 `Official/Bilibili/Txwy/KR` 时有效。`AccountSwitchEnabled` 只是 WPF 侧是否发送账号名的开关，不发给 core |
| 账号切换手动执行 | 页面动作 | 单次操作 | 不是持久化设置 |

关键点：

- WPF 的 `ClientType` 不是连接页私有选项，而是由 `GameSettings` 全局持有；连接时通过 `AsstSetInstanceOption(ClientType, ...)` 下发。切换客户端可能触发资源重载和重启提示。
- WPF 中服务器类型不是独立设置项，由 `ClientType` 派生：

| 客户端类型 | 服务器 |
| --- | --- |
| `Official` / `Bilibili` | `CN` |
| `EN` | `US` |
| `JP` | `JP` |
| `KR` | `KR` |
| `Txwy` | `ZH_TW` |

### 其它任务 · 序列化时读取全局设置

| 任务 | 读取/注入项 | 来源 | 是否在任务面板显示 |
| --- | --- | --- | --- |
| `Fight` | `client_type`、`server`、`report_to_penguin`、`report_to_yituliu`、`penguin_id`、`yituliu_id` | 全局客户端类型 + 第三方上报设置 | 否 |
| `Recruit` | `server`、企鹅物流/一图流开关与 ID | 全局客户端类型 + 第三方上报设置 | 否 |
| `DepotMaintain`（MaaWeb 未注册） | `client_type`、`server`、第三方上报项 | 同上 | 否 |
| `Mall` | 按客户端类型追加的三人专属黑名单 | 全局客户端类型 | 否，序列化时并入 |
| `Roguelike` | 干员候选按客户端过滤、主题「未适配」标记、名称本地化 | 全局客户端类型 + 界面语言/干员名语言 | 仅影响候选与展示 |
| `OperProgress` | 干员名称本地化 | 界面语言设置 | 仅展示 |
| `Fight` / 队列 | 关卡开放状态、时区、资源版本 | 全局客户端类型 | 资源与提示层 |
| `UserDataUpdate`（MaaWeb 未注册） | 一图流 API 开关与 token | 第三方设置 | 否 |

### 仅界面/队列行为联动（不作为任务参数）

- 任务禁用三态 `IsEnable = null` 与 `MainTasksInvertNullFunction`：WPF 全局开关决定未显式勾选任务的执行语义；MaaWeb 已决定不采用三态（见 [011](011-taskqueue-parity.md) P1.3），不迁移。
- `HideHoverActionButtons`、卡片日志样式、日志缩略图数量、引导、成就弹窗等：WPF 界面偏好，不属于任务执行配置。
- 外部通知、定时任务、后处理、脚本钩子、连接重试等：各有独立计划或属队列/连接执行策略，不塞进开始唤醒参数（定时/后处理见 [011](011-taskqueue-parity.md) P3，外部通知/脚本/运行时见 [018](018-global-settings-parity.md)，连接见 [004](004-connection-settings.md)）。

## 剩余差异

- **S2**：`StartUp` 已有 `account_name` 和 `start_game_enabled`，还缺账号切换开关语义及按客户端、连接模式控制显隐的规则。
- **S3**：`Fight`、`Recruit` 的 `report_to_*` 和上报 ID 仍由逐任务表单维护，待统一到第三方设置。
- **S4**：`Mall` 默认黑名单、`Roguelike` 候选过滤、关卡开放状态和资源分组加载仍需按客户端适配。

## 收敛目标与归属

| 配置域 | 收敛后归属 | 存储/来源 | 消费方式 |
| --- | --- | --- | --- |
| 全部连接参数 | 连接设置页 | 现有 `connection`（adb/地址/配置/触控/extras 等） | `/api/connect` 与 `/api/start` 自动连接共用；任务页不保存连接字段 |
| 全局游戏客户端类型 | 运行设置页 | `game.client_type` | 连接时设置 core 实例选项；派发任务时注入 `client_type`、`server`；资源与候选适配见 S4 |
| 第三方上报（企鹅物流/一图流开关与 ID） | 全局第三方设置 | [015-C](015-outbound-http-queue.md) 已加配置与企鹅 ID 回写；参数注入前保留逐任务字段 | daemon 构造 Fight/Recruit（及未来 DepotMaintain）参数时注入 |
| 账号切换/账号名 | `StartUp` 任务 | `StartUp.params` | 仅开始唤醒；按全局客户端/PC 模式显隐与清理 |
| 是否启动客户端 | `StartUp` 任务 | `StartUp.params.start_game_enabled` | WPF 存全局但只影响开始唤醒；MaaWeb 保留为任务参数更合理 |
| 各任务业务参数 | 各任务条目 | `task_queue[].params` | 原样校验/保存/热更新 |
| 服务器类型、`client_type` 派生值、客户端专属黑名单 | 不独立保存 | 由全局设置派生 | daemon 在启动/追加/热更新前覆盖生成，不作为可编辑字段暴露 |
| 客户端类型相关候选与展示 | 全局设置 + 前端偏好 | 全局客户端类型 / 界面语言 | 资源接口/前端按全局值取数、过滤、标记 |

### 开始唤醒的任务侧边界

- 保留在本任务：`account_name`、`AccountSwitchEnabled`、`start_game_enabled`。
- 不放进任务：连接参数、`client_type`、`server`、第三方上报项。
- 约束沿用 WPF：PC 连接模式或客户端类型不属于 `Official/Bilibili/Txwy/KR` 时，账号切换不可用；PC 模式下 `start_game_enabled` 视为 false。
- 账号切换「手动执行一次」如后续需要，属于动作入口，不改变配置归属。

## 收敛步骤

### S1 · 单一全局客户端类型 + 派发时注入（高优先，正确性问题）— 已落地

- [x] `game.client_type` 是唯一来源；缺失或非法时只读回退到旧 `connection.client_type`，不自动迁移。`/api/connect` 忽略请求体中的 `client_type`。
- [x] daemon 侧建立单一读取口（`config::doc_client_type`）；连接/自动连接读取全局值并下发 core；客户端类型切换策略：运行中/自动连接启动中拒绝（`409 client_type_locked`），空闲已连接自动断开，下次连接/启动生效（资源按客户端分组加载的后续处理记录在 [001](001-architecture.md)）。
- [x] 从结构化参数表单与 descriptor 移除派生字段：`StartUp.client_type`、`CloseDown.client_type`、`Fight.client_type`/`Fight.server`、`Recruit.server`；相关前端标签不再生成这些可编辑项。
- [x] 后端在构造任务参数时统一注入覆盖值（启动、自动连接启动、运行中热更新），保证即使旧配置或原始 JSON 里带旧值也不会与全局值冲突；旧值策略为「校验时忽略并清理，下次保存落盘」。
- [x] 补测试：全局客户端映射、`StartUp/Fight/Recruit/CloseDown` 参数注入、旧队列残留值不生效、自动连接取全局客户端、配置校验与读取回退。
- [x] 涉及文件面：`webui/src/tasks/task_registry.cpp`、`webui/src/config/config_store.cpp`、`webui/src/tasks/connect_request.cpp`、队列启动/热更新编排、`front/src/lib/tasks/param-schema.ts`、连接/运行设置/任务表单及 i18n；同步 [001](001-architecture.md)。

**验收**：界面上不存在逐任务的客户端类型/服务器字段；同一时刻连接与所有任务使用同一客户端类型；修改全局客户端后重启/重连得到的参数一致；旧配置和原始 API 传入冲突值不会产生分裂状态。

### S2 · 开始唤醒表单收敛 — 已落地（2027-01-02，[026 P1.4](026-task-form-gap-audit.md)）

- [x] 保持长草页不内嵌连接表单；连接未配置或失效时引导去 `/settings/connection`，Start 仍走自动连接。
- [x] 补齐 `AccountSwitchEnabled` 与 `account_name` 的联动：任务级 `gui.startup.account_switch_enabled`（缺失时按账号名非空迁移）只控制是否下发账号名，规范化时从 `params` 剥离 `AccountSwitchEnabled` / `account_switch_enabled` / `gui`；按全局连接模式/客户端类型显隐与清理。契约已同步 [001](001-architecture.md)。
- [x] `start_game_enabled` 默认 false，PC 模式隐藏并强制置 false；前端 `app-config` 快照在设置保存/连接持久化/页面聚焦时刷新。
- [x] 账号切换手动执行只作为可选动作，不引入新的配置存储（本期不加入口，见 [026 P2.7](026-task-form-gap-audit.md)）。

**验收**：开始唤醒面板只显示账号切换、账号名、是否启动客户端及必要说明；不再出现连接/客户端类型字段；账号切换在日服/国际服或 PC 模式下不可用。

### S3 · 第三方上报全局化

- [x] [015-C](015-outbound-http-queue.md) 已新增可选 `third_party` 配置（企鹅物流/一图流开关与 ID），企鹅响应 ID 仅在全局值缺失或空白时写回。[001](001-architecture.md) 记录配置与事件契约。
- [ ] daemon 构造 `Fight` / `Recruit`（及未来 `DepotMaintain`）参数时注入上报项；`UserDataUpdate` 的一图流 token 也归第三方设置。
- [ ] 过渡期：全局参数注入前，现有逐任务 `report_to_*` 和 ID 决定实际行为。切换时明确旧任务迁移策略（逐任务开关默认 false，全局默认 true），逐任务字段降级/移除，避免双源。
- [ ] 前端设置页补对应表单与 i18n；更新 `Fight/Recruit` descriptor、表单标签与测试。
- [ ] 最新 WPF 第三方设置扩展（一图流 OpenAPI token/校验、`OperBoxUseYituliuApi`、`EnableOperBoxAssist`、干员数据可用性）归 `018-global-settings-parity.md` G4，与 [015](015-outbound-http-queue.md)/[016](016-copilot-parity.md)/[017](017-toolbox-parity.md) 共用配置域与出站层；本步骤只负责上报开关/ID 的全局化。

**验收**：上报配置只需设置一次，对该任务类型全部生效；任务表单不再要求逐任务填写上报开关/ID；旧配置迁移后行为一致。

### S4 · 客户端相关派生展示/行为（按需）

- [ ] `Mall`：按全局客户端类型追加对应语言的默认黑名单（对齐 WPF 三人映射），不显示为可编辑项。
- [ ] `Roguelike`：干员候选按全局客户端过滤，主题按客户端显示「未适配」；名称本地化跟随界面偏好。
- [x] `Fight` 表单和启动预检使用全局客户端的关卡目录、活动开放状态及游戏日，派生状态不写回任务 params。Native 的全球服资源重载仍见 [003](003-backlog.md)。
- [ ] `OperProgress` 等名称本地化跟随界面语言，不进入任务参数（语言/OperNameLanguage 扩展归 [018](018-global-settings-parity.md) G9）。
- [ ] **客户端资源加载规则**：当前 MaaWeb 尚未按客户端分组加载 global 资源；最新 WPF 在 PC 模式额外加载 `platform_diff/PC/resource`，外服再加载 `platform_diff/PC/global/<client>/resource`。需与 [001](001-architecture.md) core 装载、[020](020-update-parity.md) 资源更新器及 [004](004-connection-settings.md) PC 连接联动，明确资源重载/重启策略。
- [ ] 依赖后续资源接口的项与 [011](011-taskqueue-parity.md) P2 资源接口（[014](archive/014-resource-data-api.md)/[017](017-toolbox-parity.md)）合并评估，不单独造数据通道。

## S2–S4 文档同步清单

- `001-architecture.md`：账号切换状态、第三方设置与旧 `report_*` 字段兼容策略，以及客户端资源加载规则。
- `004-connection-settings.md`：连接页继续作为唯一连接配置入口；任务页不复制连接表单；连接与游戏客户端设置的分工。
- `011-taskqueue-parity.md`：StartUp 表单跟踪 P2.4，条目级 GUI 状态按 P2.5 处理。
- `003-backlog.md`：若第三方全局设置或客户端派生行为暂缓，记入 backlog 或非目标；第三方扩展细节见 [018](018-global-settings-parity.md)。
- `018-global-settings-parity.md`：第三方 OpenAPI/干员辅助、配置档案（`custom_config` 联动）与界面语言扩展。
- i18n：新增的账号切换/客户端/第三方说明文案进 `front/src/lib/i18n/locales/`，双 locale 同步。
