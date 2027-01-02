# 023 · 资源/数据接口（二）：任务队列与工具箱候选数据

> 审计日期：2027-01-01
> 基准：`docs/plan/011-taskqueue-parity.md`、`docs/plan/archive/014-resource-data-api.md`、`docs/plan/016-copilot-parity.md`、`docs/plan/017-toolbox-parity.md`、`docs/plan/001-architecture.md`，以及本地 `~/Repo/MaaAssistantArknights/src/MaaWpfGui`。
> 目的：把 011 中“编队列表、基建方案文件列表、主题列表等”的模糊缺口拆成可执行的后端接口计划，并区分真正需要 daemon 数据接口的能力和前端静态选项。

## 审计结论

| 能力 | MaaWeb 当前状态 | 结论 |
| --- | --- | --- |
| 关卡、今日开放、活动到期 | `GET /api/resources/stages` 已落地，见 [014](archive/014-resource-data-api.md) | 不新增接口，继续复用 `StageActivitySource` |
| 材料目录、图标、仓库快照 | `GET /api/resources/items`、图标接口、`GET /api/depot` 已落地 | 不新增基础目录接口，后续按日报或仓库维护需要扩展字段 |
| 公招 Tag 词典 | `GET /api/resources/recruit-tags` 已落地 | 不新增接口 |
| 干员目录、头像 | `GET /api/resources/operators` 及头像接口已落地 | 不新增基础目录接口，OperProgress、Fiammetta 和肉鸽候选直接复用 |
| 动态小游戏目录 | 尚未实现，017 明确依赖 `StageActivityV2.miniGame` | **需要 `GET /api/resources/minigames`** |
| 内置和已导入基建方案 | [列表、详情和导入](archive/023-resource-data-api-parity-infrast.md)已实现 | [027](027-schedule-kernel.md) 负责后续时段解析 |
| 肉鸽主题、分队、开局干员候选 | 当前前端仅按旧清单静态推导，WPF 从 `resource/roguelike/*` 读取候选 | **需要肉鸽资源聚合接口**，供 P3.3 使用 |
| 信用作战/ Copilot 编队编号 | WPF 固定提供信用作战 0–4、Copilot 1–4 | 不需要编队列表接口 |
| `resource/tasks/Copilot/formation.json` | 这是编队识别与点击流程配置，不是玩家可选编队数据 | 不作为 REST 资源暴露 |
| SwitchTheme 主题名 | WPF 允许用户输入任意游戏内主题名，没有可靠的本地枚举源 | 不需要主题列表接口，保留字符串数组和 core 结果 |
| App 亮暗主题 | 属于 Web/桌面界面偏好，归 [018](018-global-settings-parity.md) | 不属于游戏资源接口 |
| 一图流干员练度 | WPF 通过第三方 OpenAPI 获取，归 [017](017-toolbox-parity.md)、[018](018-global-settings-parity.md) 和 [015](archive/015-outbound-http-queue.md) | 不放入 `/api/resources` |
| 资源版本和更新包 | 归 [020](020-update-parity.md) | 不在本计划重复实现下载或更新接口 |

三组资源接口中，基建方案已完成，动态小游戏和肉鸽资源聚合待实施。它们都由 daemon 读取或聚合数据，浏览器不直接访问 core、资源文件或第三方服务。

审计依据集中在以下 WPF 代码路径。

- `Services/StageManager.cs` 负责 `StageActivityV2`、常驻小游戏条目和活动时间窗口。
- `ViewModels/UserControl/TaskQueue/InfrastTaskUserControlModel.cs` 与 `Models/CustomInfrastConfig.cs` 负责内置基建方案、用户文件和 `plan_index`。
- `ViewModels/UserControl/TaskQueue/MallTaskUserControlModel.cs`、`ViewModels/UI/CopilotViewModel.cs` 将编队选项固定为小范围数字列表。
- `ViewModels/UserControl/TaskQueue/RoguelikeTaskUserControlModel.cs` 负责主题、分队静态表和 `resource/roguelike/{theme}/recruitment.json` 候选。

## P1 · 动态小游戏目录

### `GET /api/resources/minigames`

数据来源必须复用 `StageActivitySource` 已缓存和解析的 `StageActivityV2.json`，禁止为小游戏另建下载器或缓存文件。响应同时合并 WPF `StageManager.InitializeDefaultMiniGameEntries()` 中的常驻条目。

建议响应结构如下。

```json
{
  "available": true,
  "source": "network",
  "client_type": "Official",
  "activity_data": {
    "available": true,
    "source": "cache",
    "fetched_at": 1766700000000,
    "stale": false
  },
  "minigames": [
    {
      "value": "SS@Store@Begin",
      "display": "活动商店",
      "display_key": "Toolbox.MiniGame.Name.SsStore",
      "tip": null,
      "tip_key": "Toolbox.MiniGame.Name.SsStore.Tip",
      "category": null,
      "category_key": "Toolbox.MiniGame.Category.PermanentFeature",
      "activity": null,
      "minimum_required": null,
      "start_at": null,
      "expire_at": null,
      "status": "open",
      "source": "permanent"
    }
  ]
}
```

字段约定如下。

- `value` 是提交给 core 的任务值，必须保留原文，不由前端拼接。
- `display`、`tip` 是数据原文或已知回退文本。`display_key`、`tip_key` 和 `category_key` 允许前端复用 MaaWpfGui 词典。
- `start_at`、`expire_at` 使用 epoch ms。常驻条目为空。
- `status` 使用 `open`、`upcoming`、`expired`。没有时间窗的常驻条目为 `open`。
- `minimum_required` 保留原始版本字符串。首版只返回兼容性信息，不在 daemon 过滤，前端可按 `/api/status.core_version` 显示低版本提示。
- `source` 使用 `permanent`、`activity`、`resource`。`resource` 代表本地任务资源文件生成的条目。
- 默认返回全部有效条目，前端默认只展示 `open`，并保留 `upcoming`、`expired` 供已保存任务回显和状态提示。这样既贴近 WPF 当前小游戏菜单，又不会丢失用户配置。

数据合并范围应覆盖以下来源。

1. `StageActivityV2` 当前客户端分节的 `miniGame`，支持对象和数组两种格式，兼容大小写别名。
2. WPF 常驻条目，包括活动商店、绿票商店、黄票商店、红票商店、RA 商店、自动提升潜能、材料合成、SecretFront、生息演算和卫戍协议。
3. `resource/tasks/MiniGame/*.json`、`resource/tasks/RA/*.json`、`resource/tasks/StrongholdProtocol/*.json` 可以在实现阶段用于校验 core 任务值是否存在，但不作为浏览器目录的主要来源，原始 core 任务配置不直接下发。

验收要求如下。

- 缺少资源目录、活动缓存损坏、联网失败时仍返回 200 和常驻条目。
- 活动条目的时间状态和 `/api/resources/stages` 使用同一份 `StageActivitySource` 结果。
- 资源热更或客户端切换后下一次请求返回新快照，不需要重启 daemon。
- 相同 `value` 的条目按常驻优先、活动数据追加的顺序去重，保留来源字段。
- doctest 覆盖对象/数组格式、时间边界、过期回显、最低版本字段和无缓存降级。

## P1 · 基建方案目录与导入

[基建方案接口与任务参数联动](archive/023-resource-data-api-parity-infrast.md)已完成，现行接口见 [001](001-architecture.md#基建方案目录与导入)，前端见 [011 P2.2](011-taskqueue-parity.md#p22-infrast-基建换班)。

> **已重开（2027-01-02，[027](027-schedule-kernel.md) / [000](000-overview.md) D27）**：本节原先决定「daemon 不实现 WPF 的 `plan_index = -1` 时间轮换、由前端按 `period` 选择」。该决定已推翻：统一日程内核落地后由 **daemon 按本机墙钟**解析 `gui.infrast.plan_auto`（命中 `period` 闭区间，否则回落首项并告警），`params.plan_index` 仅在 `plan_auto` 缺省时生效；`start > end` 的跨午夜区间在校验时报错（D27c）。前端不再用浏览器时钟解析、不再在保存或启动前改写 `plan_index`。当前实现仍是前端解析，日程内核的接口与实施计划见 [001](001-architecture.md) 与 [011](011-taskqueue-parity.md) P2.2。

## P2 · 肉鸽资源聚合

011 的 P3.3 要求主题、难度、策略、分队、开局干员和收藏品选项随资源变化。WPF 当前实现把部分分队字典写在 `RoguelikeTaskUserControlModel`，并从 `resource/roguelike/{theme}/recruitment.json` 读取开局干员候选。前端继续复制这些清单会在资源更新后失效，因此需要一个只读聚合接口。

### `GET /api/resources/roguelike`

首版返回当前资源包能识别的主题和每个主题的候选元数据。

```json
{
  "available": true,
  "source": "base",
  "themes": [
    {
      "id": "Sami",
      "label_key": "Roguelike.Theme.Sami",
      "difficulty_max": 15,
      "modes": [
        { "value": 0, "label_key": "Roguelike.Strategy.Exp" }
      ],
      "squads": [
        { "value": "集群分队", "label_key": "Roguelike.Squad.Gathering" }
      ],
      "core_chars": [
        { "id": "char_002_amiya", "name": "阿米娅" }
      ],
      "monthly_squad": {
        "available": true,
        "entries": []
      },
      "files": {
        "recruitment": true,
        "monthly_squad": true
      }
    }
  ]
}
```

实现要求如下。

- 主题目录来源于 `resource/roguelike/*`，不得把不存在的主题返回为可选项。`BlackFlow` 等特殊主题按任务注册表和当前 core 版本能力标记。
- `core_chars` 从 `recruitment.json` 解析并通过干员目录归一化 ID。无法归一化的旧名字保留原文并标记 `unresolved:true`，不能静默丢弃。
- `monthly_squad` 只返回结构化目标，供前端展示和校验。执行仍由 core 任务参数负责。
- 模式、难度上限和分队候选应带稳定值和可选 i18n key。前端不得依赖主题名称推导整套候选表。
- 不返回完整培养优先级、偏移规则和未公开的 core 内部配置。需要编辑原始 JSON 时仍走任务参数逃生口。
- 缺少某个主题文件时保留主题条目并把对应 `files` 字段置为 false，接口仍返回 200。

这个接口先服务 P3.3 的主题和开局候选。Copilot 自动编队的“第 1–4 编队”仍是独立的固定选项，不由此接口替代。

## 不新增的接口

以下候选在审计后明确不立项。

- **编队列表**。WPF 的 Mall 只提供“当前编队”加 1–4，Copilot 只提供 1–4。`formation.json` 是识别流程，不包含玩家编队名称或数量。MaaWeb 继续把范围作为前端常量，并在 core 拒绝时显示错误。
- **SwitchTheme 主题列表**。游戏主题名称不是资源包中的稳定枚举，WPF 也允许用户输入新主题。服务端只负责透传 `themes` 数组和回流 core 的成功、已设置、未找到事件。
- **基建房间和无人机用途列表**。WPF 当前值是稳定的 core 枚举，已经由 descriptor 和前端 i18n 表达。只有当 core 合法值发生版本分叉时，才把它们并入任务描述符或新资源快照。
- **一图流干员练度**。这是第三方联网数据，不属于本地资源目录。同步触发、token 校验和 `OperBoxData.json` 回写沿用 017、018、015 的计划。
- **资源版本接口**。版本、更新检查、资源包下载和应用归 020。资源目录接口可以在响应中附带 `source` 和可用性，不复制更新状态机。

## 与其他计划的边界

- [011](011-taskqueue-parity.md) 负责任务表单消费 `minigames`、基建方案和肉鸽聚合数据。
- [016](016-copilot-parity.md) 只消费固定编队范围和干员目录，不在本计划实现作业库、评分或一图流辅助编队。
- [017](017-toolbox-parity.md) 负责小游戏页面、MiniGame 参数和干员练度同步，`minigames` 接口由本计划提供。
- [018](018-global-settings-parity.md) 负责第三方设置、界面主题、任务级 GUI 状态和配置持久化。
- [020](020-update-parity.md) 负责资源更新器和版本信息。
- [027](027-schedule-kernel.md) 负责统一日程内核：`gui.infrast.plan_auto` 的 daemon 侧时段解析、基建周排班生效与执行记录；本计划只提供基建方案目录、详情与导入接口。

## 实施顺序与同步清单

1. 先实现 `GET /api/resources/minigames`，复用 `StageActivitySource`，同步 001 的 REST 表和活动数据段落。
2. 最后实现 `GET /api/resources/roguelike`，再推进 011 P3.3 的完整表单。
3. 每个接口都加入 `bind_resources_api` 和 `DaemonApp` 装配，头文件放在 `webui/include/resources/`，实现放在对应 `webui/src/resources/`。
4. 所有资源读取都采用快照语义。请求期间不持有任务运行锁，不调用 MaaCore，不在 HTTP 线程执行长时间联网操作。
5. 非回环访问继续使用现有 D15 鉴权。资源缺失优先返回可降级的 200，输入错误和越权访问返回稳定错误码。

## 需要同步的文档

- [ ] 动工前把小游戏与肉鸽两组接口加入 [001](001-architecture.md) REST 表、错误码目录和资源模块结构。
- [ ] 为这两组接口补 doctest 和 Stub HTTP 冒烟。联网活动数据继续使用假 `HttpTransport`，不依赖真实公网。
