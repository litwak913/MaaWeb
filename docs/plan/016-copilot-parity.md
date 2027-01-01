# 016 · Copilot 自动战斗对齐计划（对标 MaaWpfGui）

> 基准：`MaaWpfGui/ViewModels/UI/CopilotViewModel.cs`、`Views/UI/CopilotView.xaml`、`Configuration/Single/Settings/Copilot.cs`、`Models/Copilot/*`、`ViewModels/Items/CopilotItemViewModel.cs`、`Helper/CopilotHelper.cs`、`Models/AsstTasks/AsstCopilotTask.cs`、`Models/AsstTasks/AsstSSSCopilotTask.cs`。
> 现状：P0 前后端已完成，接口见 [001 · Copilot 单作业](001-architecture.md#copilot-单作业)。浏览器与 Stub 联调已通过，Native 真机执行已验收（2027-01-02）。
> 关联：[M4 Copilot MVP 验收](002-mvp.md)、[REST/WS/配置](001-architecture.md)、[backlog](003-backlog.md)、[任务队列](011-taskqueue-parity.md)、[全局客户端/第三方设置](013-task-settings-linkage.md)、[资源/干员](archive/014-resource-data-api.md)、[出站 HTTP](015-outbound-http-queue.md)、[工具箱 / OperBox](017-toolbox-parity.md)、[全局设置 / 脚本钩子](018-global-settings-parity.md)。
> 性质：把 `002-mvp.md` M4 的「粘贴/导入 + 执行」最小验收扩展为 Copilot 全量对齐计划。既有决策不变（D1 核心闭环优先、D4 无 SSR、D15 安全模型、D21 i18n）。

## 原则与边界

- **后端持有作业文件与执行**：作业 JSON 由 daemon 校验并落盘到数据目录，通过 Copilot 专用端点一次性执行；浏览器与 desktop 壳同等访问。
- **网络访问集中 daemon**：prts.plus 作业拉取、作业集解析、评分、一图流干员数据拉取统一经 `015-outbound-http-queue.md` 的 `net::HttpClient`，禁止前端直连（远程客户端共享缓存与统一代理）。
- **MVP 先行**：先满足 M4 验收（一份合法作业能开打并看到日志流），作业库、编队辅助、评分等按 P1/P2 逐步补齐。
- **与任务队列的关系**：Copilot 页面独立，但执行仍复用任务链/运行态/日志流；`Copilot`/`SSSCopilot`/`ParadoxCopilot`/`SingleStep` 等任务的执行与停止状态机沿用现有 `POST /api/start` / `POST /api/stop` 语义。

## 现状差异速览

MaaWpfGui Copilot 已包含：

- **输入与作业库**：粘贴 JSON / 文件导入、剪贴板粘贴、`config/copilot/` 作业库与 `TaskList` 持久化、树形文件列表、作业添加/删除/排序/勾选/重命名、多任务列表顺序执行（`UseCopilotList`）；
- **作业站协议**：`maa://<id>`、`prts://<id>`、`prts://s<id>` 作业与作业集解析、prts.plus API 拉取与错误态、缓存、作业元数据展示；
- **任务类型**：`Copilot`（常规/活动关、主线、SideStory、SSS、悖论模拟）、`SSSCopilot`、`ParadoxCopilot`；作业页分类 Tab；
- **执行选项**：AutoSquad、UseFormation/SelectFormation、IgnoreRequirements、SupportUnitUsage、AddTrust、UserAdditional（干员技能/模组覆盖）、UseOperBoxAssist、UseSanityPotion、LoopTimes；
- **校验与展示**：作业要求（精英化/等级/技能/模组/潜能）展示与校验、舞台名识别、作业信息/地图/视频/prts.plus 链接、执行日志；
- **反馈与联动**：作业点赞/评分（prts.plus，按成功执行且同一作业全部成功再点赞）、`copilot_id` 记录、脚本钩子（`CopilotWithScript`，见 [018](018-global-settings-parity.md)）、任务完成/错误通知（见 [018](018-global-settings-parity.md)）。

MaaWeb 已支持本地单作业导入、预览、执行和日志展示。作业库、作业站、执行选项及反馈联动待实现。

## 优先级总表

| 优先级 | 主题 | 主要改动面 | 说明 |
| --- | --- | --- | --- |
| **P0** | M4 最小闭环：上传/校验/落盘 + 粘贴/导入 + 执行 + 日志流 | 前后端 | 满足 [002](002-mvp.md) M4 验收，不做作业库与作业站拉取 |
| **P1** | 作业库、作业站协议、任务类型分类、多作业列表执行、基本执行选项 | 前后端 + 配置 schema + [015](015-outbound-http-queue.md) 出站 HTTP | 高频可用能力 |
| **P2** | 编队辅助（AutoSquad/编队/支援/干员覆盖）、OperBox 辅助编队、评分点赞、脚本与通知联动 | 后端 + 前端 + [017](017-toolbox-parity.md)/[018](018-global-settings-parity.md)/[015](015-outbound-http-queue.md) | 依赖资源与第三方设置 |
| **P3** | SSS/悖论模拟完整编辑/展示等长尾 | 前端为主 | 按需 |

## P0 · M4 最小闭环

- [x] **API 契约**：`POST /api/copilot/upload` 接收 `{filename,content}`，其中 `content` 为 JSON 文本。返回 `201 {filename,stage_name,task_type}`，执行时将返回的文件名传给 `POST /api/copilot` 的 `{filename,task_type?}`。详见 [001](001-architecture.md#copilot-单作业)。
- [x] **后端执行编排**：`Copilot`、`SSSCopilot`、`ParadoxCopilot` 单作业均通过绝对路径参数 `filename` 追加。复用 Depot 的临时任务流程、自动连接、互斥、回滚与 `POST /api/stop`。保留持久化队列中三种任务的原始 JSON 参数透传行为。
- [x] **日志与状态**：沿用 WS 生命周期事件和 `run_source:"tool"`，增加 `copilot_action`、`copilot_file_read_error`、`copilot_stage_not_supported`，Stub 可回放动作序列。
- [x] **前端页面**：支持文件选择、拖拽、快捷粘贴和手动编辑。预览关卡、类型与作业说明，点击开始时上传校验并执行。展示校验错误、执行状态、取消连接和停止操作，复用 `run-log`/`log-view` 筛选单作业日志。
- [x] **安全**：作业上限 1 MiB，原始文件名仅作校验。服务端分配独立文件名并原子写入 `<data>/copilot/`，执行前复查文件和内容。沿用 D15 鉴权。
- [x] **真机执行**（2027-01-02）：官服演习模式，`~/maarel` core v6.24.0-beta.2，MaaFw / MaaLinuxControlUnit，`os-ex-6.json`（OS-EX-6，编队已由用户准备）。上传返回 `201 {filename,stage_name:"act46side_ex06",task_type:"Copilot"}`，执行后状态为 `run_source:"tool"`、`current_chain:"Copilot"`、`active_tasks:[]`；WS 收到 `copilot_action` 顺序 `SwitchSpeed` → `Deploy`（塔露拉）→ `SkillDaemon`，`BattleProcessTask` 保存 `debug/map` 调试图未崩溃（确认 `RTLD_DEEPBIND` 修复有效），51.756 秒收到 `task_chain(completed)` 与 `completed`，游戏画面为三星「行动结束」。首次尝试记录见 [002](002-mvp.md)。真机手动停止未在本轮复测（Stub 已覆盖）。

**后端验证（2026-12-30）**：本地 30 份普通作业、77 份保全作业通过上传校验。Stub HTTP/WS 冒烟覆盖三类任务、动作与完成事件、重复提交、取消自动连接、停止及大小限制。Native 契约测试通过临时文件验证三类作业的 `append_task` 和 `clear_tasks`，未启动战斗。

**前端验证（2026-12-31）**：无头 Edge + 隔离 Stub 使用 OF-1、交战荒野 SSS 作业和合成的 `mem_` 样例验证导入、三类运行、动作日志、完成和停止。覆盖无效 JSON、字段路径、UTF-8 大小限制、连接失败与取消、队列草稿保留、同名队列任务与 Depot 日志隔离、断线重连、中英文及窄屏。剪贴板权限分支、文件丢失及任务追加阶段的两类错误通过浏览器模拟验证。

**验收**：粘贴一份社区 Copilot JSON 或导入文件后能通过页面启动，日志流看到 Copilot 步骤与完成/错误事件；非法 JSON/超大文件得到稳定错误码提示；Stop 立即生效；重复提交被运行状态机拒绝。

## P1 · 作业库、协议与基础执行

- [ ] **配置与存储**（同步 [001](001-architecture.md)）：新增 `copilot` 配置域（对齐 WPF `Copilot`：`task_list`、`use_copilot_list`、`loop_times`、`use_formation`、`select_formation`、`support_mode`、`enable_user_additional`、`user_additional` 等按实施阶段裁剪）；`config/copilot/` 作业文件目录；`copilot_id`/`is_raid`/`is_checked` 等条目元数据。
- [ ] **作业库 UI**：文件树/列表（增删、重命名、排序、勾选、多选执行）、本地导入/粘贴保存、重载与删除确认；作业详情（关卡、干员、要求、`MinimumRequired` 版本提示）。
- [ ] **作业站协议**（经 [015](015-outbound-http-queue.md) `net::HttpClient`）：解析 `maa://`、`prts://`、`prts://s` 前缀；拉取 prts.plus 作业与作业集 API、状态映射（成功/未找到/网络错误/版本不符）、ETag/缓存策略；作业集展开为多条作业；错误文案进 i18n。
- [ ] **任务类型与分类**：Copilot / SSSCopilot / ParadoxCopilot 适配与前端分类 Tab（主线与 SideStory / SSS / 悖论模拟 / 其他活动关）；分类仅影响候选/展示，不改变执行状态机。
- [ ] **多作业列表执行**：`UseCopilotList` 顺序执行勾选作业、失败处理、`LoopTimes`、理智药开关（对齐 WPF 字段）；状态/日志呈现与队列页一致性。
- [ ] **基础选项**：`IgnoreRequirements`、`SupportUnitUsage`、`AutoSquad`、`UseFormation`/`SelectFormation` 的表单与序列化；编队选项沿用 WPF 固定的 1–4 编号，不新增编队列表接口，core 不支持时给出明确降级提示。
- [ ] **日志与错误**：Copilot 子任务事件沿用现有 normalizer；补充作业解析/网络/参数错误 kind 与 i18n。

**验收**：`prts://` 作业与本地 JSON 均可加入作业库并执行；作业集可展开；多作业按勾选顺序执行；执行失败不误点赞、不产生重复任务链；prts.plus 断网/404 有明确提示且不影响本地作业。

## P2 · 编队辅助、评分与联动

- [ ] **UserAdditional**：干员额外技能/模组覆盖表（增删/编辑/校验），`EnableUserAdditional` 开关，提交时并入 Copilot 参数。
- [ ] **OperBox 辅助编队**：复用 [017](017-toolbox-parity.md) 的干员识别数据落盘（`OperBoxData.json`）与 [018](018-global-settings-parity.md) 第三方设置 `YituliuOpenApiToken` / `OperBoxUseYituliuApi` / `EnableOperBoxAssist`；数据可用性判定（source=yituliu 且含技能信息）与界面禁用态；同步时间展示与手动同步。
- [ ] **作业评分/点赞**：作业成功完成后按 WPF 语义请求评分（同一作业全部执行成功才点赞、本地/作业站 ID 区分、最近评分去重），失败静默记录日志；不阻塞任务执行。
- [ ] **脚本与通知联动**：Copilot 执行前后脚本钩子（`ExecuteScriptOnCopilot` 等，归 [018](018-global-settings-parity.md)）、完成/错误通知（归 [018](018-global-settings-parity.md)），仅在对应模块落地后接入。
- [ ] **作业站链接**：地图/视频/prts.plus 外链核对与 i18n。

**验收**：一图流干员数据可用时启用辅助编队并成功生成编队；UserAdditional 覆盖生效；作业成功后点赞一次、失败不点赞；脚本/通知开关遵循 [018](018-global-settings-parity.md) 配置。

## 配置 / API 变更面（动工前同步 [001](001-architecture.md)）

- **配置**：`copilot` 域（TaskList 元数据、执行选项、UserAdditional），文件仍落 `<data>/config/copilot/`（或复用 `<data>/copilot/`，落地时定）；凭据/一图流 token 归 [018](018-global-settings-parity.md) 第三方设置。
- **REST/WS**：`POST /api/copilot/upload`、作业库 CRUD/拉取/评分端点（按需新增，建议 `/api/copilot/*` 命名空间）；执行沿用 `POST /api/copilot` 与共享任务状态机。错误码延续 `error-message.ts` 的 code 化规范。
- **资源依赖**：干员/关卡/作业要求数据依赖 [014](archive/014-resource-data-api.md)，动态候选数据审计见 [023](023-resource-data-api-parity.md)，工具箱联动见 [017](017-toolbox-parity.md)；网络依赖 [015](015-outbound-http-queue.md)。编队编号沿用 WPF 固定的 1–4，不等待编队列表接口。
- **测试**：daemon 端作业 JSON 校验/文件落盘/协议解析/错误态单测（doctest），WS 事件归一化回归；前端 MVP 不立测试（与项目约定一致），手动/无头冒烟。

## 非目标 / 有意取舍

- 不实现 `VideoRecognition` 作业支持（WPF 已明确仅保留 JSON 作业）；`VideoRecognition` 仅作为 core 任务类型保留透传。
- 不在前端直接访问 prts.plus（远程访问与缓存一致性要求）。
- 不重画 Copilot 的 WPF 动画/卡片样式；日志复用统一日志组件。
- 作业站协议若上游变更，回退为本地 JSON 作业可用。
