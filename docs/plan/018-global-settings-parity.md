# 018 · 全局设置与运行时对齐计划（对标 MaaWpfGui）

> 基准：`MaaWpfGui/Views/UI/SettingsView.xaml`、`ViewModels/UI/SettingsViewModel.cs`、`Views/UserControl/Settings/*`、`ViewModels/UserControl/Settings/*`、`Configuration/Global/*`、`Configuration/Single/Settings/*`、`Services/Notification/*`、`Services/ExternalNotification/*`、`Services/HotKeys/*`、`Helper/AchievementTrackerHelper.cs`、`Models/Achievement.cs`。
> 现状：前端设置仅 `settings/{game,connection,appearance,advanced}` 四分区（game=全局客户端类型、connection=[004](004-connection-settings.md) 最小表单、appearance=亮暗/语言、advanced=占位）；配置仅 `listen/game/connection/task_queue/gui`；无通知、脚本、启动、性能、成就、更新、反馈、公告、设置搜索/高级分区等域。
> 关联：[REST/WS/配置](001-architecture.md)、[backlog](003-backlog.md)、[连接设置](004-connection-settings.md)、[任务队列/后处理/定时](011-taskqueue-parity.md)、[任务配置与设置联动](013-task-settings-linkage.md)、[出站 HTTP](archive/015-outbound-http-queue.md)、[Copilot](016-copilot-parity.md)、[工具箱](017-toolbox-parity.md)、[作战日报](019-daily-report.md)、[更新与版本管理](020-update-parity.md)。
> 性质：设置页壳层 + 尚未归属其它独立计划的全局/运行时设置域汇总。连接设置以 [004](004-connection-settings.md) 为准、客户端/第三方上报联动以 [013](013-task-settings-linkage.md) 为准、更新/版本管理以 [020](020-update-parity.md) 为准、日报以 [019](019-daily-report.md) 为准；本文不重复定义它们，只定义设置页容器与剩余域。

## 原则与边界

- **单一事实来源**：全局设置归 daemon 配置，任务参数只存任务自身选项（[013](013-task-settings-linkage.md) 原则）；多端浏览器修改设置需经 `PUT /api/config`（或域级端点）串行写入并处理冲突/运行中锁定。
- **平台能力显式降级**：模拟器/PC 客户端启动、开机自启、托盘、窗口置顶、防睡眠/关机、脚本执行等按平台标注支持矩阵；Web/远程不可用能力不得伪装成功。
- **安全边界（D15）**：设置页/脚本/远程控制/文件路径在非回环远程访问下风险放大——脚本路径执行、任意程序启动、支持包导出、远程控制端点必须要求本地 loopback 或显式确认/开关，并在 [001](001-architecture.md) 记录威胁面；不得允许远程客户端默认触发本机脚本。
- **不改变既有决策**：D21 i18n 首发 zh-cn/en-us；新增显示语言需单开决策；界面个性化可部分列为非目标。

## 优先级总表

| 优先级 | 主题 | 主要改动面 | 说明 |
| --- | --- | --- | --- |
| **P1** | 设置页壳层 + 配置管理（多档案/导入导出） | 前端 + 配置层 + [001](001-architecture.md) | 设置项爆炸前的必要容器；WPF 导入器归此 |
| **P1** | 启动设置 + 运行时游戏设置 + 脚本钩子 | daemon 配置/平台能力 + 前端 | 高频且涉及定时/后处理/通知联动；脚本需先定安全策略 |
| **P1** | 通知系统 + 停滞检测 + 外部通知渠道 | daemon 新模块 + 配置 + 前端；复用 [015](archive/015-outbound-http-queue.md) HttpQueue | 原 [003](003-backlog.md) P2 外部通知渠道条目并入本文，补全触发/策略/历史/停滞计时 |
| **P2** | 第三方服务扩展（一图流 OpenAPI / OperBox 辅助） | 配置 + [015](archive/015-outbound-http-queue.md) HttpClient + [017](017-toolbox-parity.md)/[016](016-copilot-parity.md) | [013](013-task-settings-linkage.md) S3 仅覆盖上报开关/ID，此处补 OpenAPI 与干员数据 |
| **P2** | 远程控制设置与执行器 | daemon + 配置 + [015](archive/015-outbound-http-queue.md) | 对齐 WPF RemoteControlService（原 [003](003-backlog.md) P2 增强条目并入，保留 WS 推送方向） |
| **P2** | 成就系统 | 前端 + 配置/持久化 | 需确认移植范围；不移植则写入 [003](003-backlog.md) 非目标 |
| **P2** | 问题反馈 / 关于 / 公告 | daemon/前端 + [015](archive/015-outbound-http-queue.md) | 支持包生成（脱敏/分卷）、清缓存、外链、公告拉取与不再提示 |
| **P2** | 性能设置 / GPU / OCR 兼容测试 | daemon + 前端 + core/desktop 能力 | 平台差异大，Windows 优先，Linux/macOS 降级 |
| **P3** | 界面个性化 / 背景 / 主题 / 窗口 / 本地化扩展 | 前端 + desktop/配置 | 含背景图、莫奈取色、交互式背景、日志卡片/缩略图、标题栏/托盘/窗口位置、日志时间格式、过渡速度、隐藏悬停按钮、OperNameLanguage 与 5 语言扩展 |
| **P3** | 首次引导 Guide | 前端 + 配置持久化 | 当前 [011](011-taskqueue-parity.md) P3.5 一行；若做可在本页细化或单开 |

## P1 · 设置页壳层与配置管理（G1）

- [ ] **设置页壳层**：分区导航支持搜索/过滤与命中高亮（对齐 WPF `SettingsSearchBar`）、高级设置显示/隐藏开关并持久化（`gui.show_advanced_settings`）、分区排序拖拽（同组内）与折叠状态持久化（`gui.setting_orders`/`collapse_states`）；窄屏可折叠侧栏/抽屉；设置内容分区仍按现有子路由布局，不引入 SSR。
- [ ] **多配置档案**：对齐 WPF `ConfigFactory` + `SwitchConfiguration`文案：创建/切换/删除配置档案（默认名时间戳、重名校验、仅剩一个时禁止删除）、运行中禁止切换；复制配置时对任务执行记录调用 `ClearTaskData`（见 [011](011-taskqueue-parity.md) P2.5）；确定磁盘布局（建议 `config/profiles/<name>/maaweb.json` 或单文件 `configurations` 映射，落地前同步 [001](001-architecture.md) 配置版本/迁移策略；保持向后兼容现有 `maaweb.json`）。
- [ ] **配置导入导出 / WPF 只读导入器**：`gui.json`/`gui.new.json` → MaaWeb 配置一次性只读导入（存在 `maaweb.json` 时不读旧文件，沿用 [003](003-backlog.md) 决策）；导入范围映射文档（连接、客户端类型、任务队列核心字段、通知/第三方可映射项；不支持的字段记录 warning）；配置导出/备份（含 `.bak` 语义）与损坏恢复提示。
- [ ] **API 变更面**（同步 [001](001-architecture.md)）：配置档案列表/切换/复制/删除端点或扩展 `/api/config`（`GET/PUT /api/config` 保持整份替换语义，档案操作走独立端点更清晰）；错误码 `config_*` 扩展；运行中/自动连接启动中切换配置拒绝策略；CLI `--config` 与档案的优先关系。
- [ ] 审美与交互延续现有 shadcn-svelte 组件与 i18n 键复用策略（D18/D21）。

**验收**：可创建/切换/删除/复制配置档案，重启后保留上次选择；运行中切换被拒且状态不撕裂；WPF 配置导入器对缺失/损坏/旧版本文件有明确提示且不覆盖已有配置；设置搜索/高级开关/排序/折叠刷新后保留。

## P1 · 启动设置、运行时游戏设置与脚本钩子（G2）

- [ ] **配置域**（同步 [001](001-architecture.md) 配置 schema）：
  - `startup`：对齐 WPF `StartUpSettings`/`Gui.MinimizeOnStartup`/自启：`launch_on_system_startup`（Windows 注册表 / Linux XDG autostart / macOS 暂不支持）、`run_directly`、`minimize_directly`、`skip_startup_auto_run_after_update`、模拟器侧（`start_emulator`、`emulator_path`、`emulator_add_command`、`emulator_wait_seconds`、`restart_emulator_when_adb_failed`）与 PC 客户端侧（`start_pc_client`、`pc_client_path`、`pc_client_add_command`、`pc_client_wait_seconds`、`restart_pc_client_when_connect_failed`）；
  - `game.runtime`（[013](archive/013-task-settings-linkage-completed.md) S1 扩展 `game`）：`deploy_with_pause`、`roguelike_delay_abort_until_combat_complete`、`enable_pre_run_script`/`pre_run_script`、`enable_post_run_script`/`post_run_script`、`execute_script_on_copilot`/`execute_script_on_manual_stop`、`block_sleep`/`block_sleep_with_screen_on`、`run_duration_limit_enabled`/`run_duration_limit_minutes`/`run_duration_limit_execute_post_actions`（真正执行归 [011](011-taskqueue-parity.md) P3.5 / 后处理归 [011](011-taskqueue-parity.md) P3.1；这里只存配置与表单）。
  - 备注：`DeploymentWithPause`/`BlockSleep` 等需与 core 实例选项/平台 API 对接，落地前确认 `AsstSetInstanceOption`/平台接口（Windows `SetThreadExecutionState`、Linux 对应机制）。
- [ ] **启动执行链**：外部启动 daemon 时按 `startup` 配置执行启动模拟器/PC 客户端（可执行文件存在校验、等待秒数、附加命令拆分、失败日志与不阻塞 daemon 启动）；与 [004](004-connection-settings.md) 连接重试策略、[016](016-copilot-parity.md) 更新后重启联动（`--skip-startup-auto-run` 等参数若做需同步 entry 解析）。
- [ ] **脚本钩子**：开始前/结束后脚本执行（Shell / 平台命令，工作目录/超时/输出日志、失败语义对齐 WPF `RunScript`：开始前失败是否继续任务需明确写 [001](001-architecture.md)）；`ExecuteScriptOnCopilot`/`ExecuteScriptOnManualStop` 与 [016](016-copilot-parity.md)、[011](011-taskqueue-parity.md) 停止/后处理路径对接；**安全**：脚本配置与触发在远程会话需显式禁止或二次确认，脚本路径/命令不进日志敏感信息。
- [ ] **启动设置 UI**：设置页新增「启动」分区；平台不可用控件禁用并给出原因；文件路径输入在浏览器无本机文件选择器时采用文本 + 后端校验（与 [004](004-connection-settings.md) C4 一致）。
- [ ] **与 [004](004-connection-settings.md) 边界**：连接页保持连接参数；重连策略（`RetryOnDisconnected`/`AllowAdbRestart`/`AllowAdbHardRestart`）仍在 [004](004-connection-settings.md) C3 实现，不在此重复。

**验收**：配置持久化并回显；模拟器/PC 客户端路径校验与启动等待在对应平台可用、其它平台明确降级；运行时长到点停止/后处理联动正确；脚本开关关闭时不执行，开启后按开始/结束/手动停止/Copilot 条件触发且失败有日志；远程无确认无法触发本机脚本。

## P1 · 通知系统、停滞检测与外部通知（G3）

- [ ] **通知架构**（daemon 新模块，建议 `notify/`，同步 [001](001-architecture.md) 结构与规则）：任务日志/事件进入统一通知路由（对应 WPF `NotificationService`）：完成/错误/停滞/定时前提醒等结构化 `NotificationMessage`（kind + title/content + source）；日志仍由现有 `task_chain`/`subtask` 广播，不重复推送；通知历史（内存/有限持久化，按 source 清空）与投递策略分离。
- [ ] **停滞检测**（对齐 WPF `RunningState.StallOccurred`）：运行中若长时间无输出活动触发停滞告警与周期提醒（`stall_timeout_enabled`、`stall_timeout_minutes`、`reminder_interval_minutes`）；由 daemon 根据任务运行态与事件活动计时（不得在 core 回调线程做计时/IO）；Stop/完成/错误时重置；事件/日志 kind 与 i18n 补齐。
- [ ] **配置域**（同步 [001](001-architecture.md)）：`notifications`：`stall_timeout_enabled`/`stall_timeout_minutes`/`reminder_interval_minutes`、`use_system_notify`（daemon 通知路由产出结构化通知，本机投递在 desktop 壳 provider：WinRT Toast / libnotify / UserNotifications；SDL `SDL_notification` 属 3.6 API、不在 D24 `3.4.22` 首期范围，待 3.6 正式版且验证 macOS `.app` bundle 打包后再作为候选 provider。浏览器场景可用 Notification API 或仅页内 toast，能力降级需写清）、`external`：`enable`、投递策略（`send_when_complete`/`send_when_error`/`send_when_stalled`/`send_before_scheduled_start`/`send_after_log_count`/`new_log_count`/`send_when_content_matches`/`whitelist`/`include_previous_logs`/`max_entries`/`time_minutes`/`filter_previous_logs`/`blacklist`）、渠道列表（Smtp/ServerChan/Discord/DingTalk/Telegram/Bark/Qmsg/Gotify/CustomWebhook 及字段，凭据加密存储，复用 WPF 配置形态并适配 [001](001-architecture.md) 版本）。
- [ ] **外部通知投递**：渠道 provider 接口对齐 WPF `IExternalNotificationProvider` 语义，全部走 [015](archive/015-outbound-http-queue.md) `net::HttpQueue`（SMTP 需邮件协议传输，可单列客户端/复用 libcurl）；测试发送按钮、失败日志脱敏、发送计数触发重置语义与 WPF 一致（发送即重置而非等待完成）；定时前通知与 [011](011-taskqueue-parity.md) P3.2 定时器联动。
- [ ] **前端**：设置页新增「通知」分区（系统通知/停滞超时/外部通知渠道增删改与测试）；通知事件展示与日志/状态一致；i18n 文案抽取 WPF 键。

**验收**：Stub 下模拟停滞触发告警与外部通知测试发送；真实 HTTP 渠道（至少一个 Webhook/ServerChan）可在本地假服务端验证请求体与重试；完成/错误/停滞/定时前/日志条数/白名单触发条件各自生效；凭据不以明文进入日志/GET 响应（或按 [001](001-architecture.md) 脱敏策略）。

## P2 · 第三方服务扩展（G4）

- [ ] 扩展 [013](013-task-settings-linkage.md) S3/`third_party` 配置域：`penguin_id`、`report_to_penguin`、`report_to_yituliu`（[013](013-task-settings-linkage.md) S3 已规划）之外，新增 `yituliu_open_api_token`（加密存储/响应脱敏）、`oper_box_use_yituliu_api`、`enable_oper_box_assist`；对齐 WPF `ThirdParty`。
- [ ] 一图流 OpenAPI：经 [015](archive/015-outbound-http-queue.md) `HttpClient` 调用干员信息接口（`GET` 带 token），映射业务码（200/20010/20027/网络错误）到稳定错误码与校验结果（valid/write_only/invalid/network，对应 WPF 校验提示）；token 校验动作与干员数据同步由 [017](017-toolbox-parity.md) 触发。
- [ ] 干员数据可用性判定与同步时间：对齐 `OperBoxAssistHelper`（source=yituliu 且 own_opers 含技能信息才可启用辅助编队）；[016](016-copilot-parity.md)/[017](017-toolbox-parity.md) 读取同一事实来源与落盘文件，不各自造数据通道。
- [ ] 前端设置页新增「第三方服务」分区（企鹅/一图流上报开关与 ID、OpenAPI token 校验与状态、干员识别来源、辅助编队开关及不可用原因）；密码类输入框只显示掩码/不回显明文。

**验收**：Token 校验四种结果可区分展示；切换干员识别来源后 [017](017-toolbox-parity.md) 拉取并落盘，[016](016-copilot-parity.md) 可见辅助编队开关可用性变化；上报配置与任务参数脱钩、任务表单不再逐任务填写（[013](013-task-settings-linkage.md) S3 验收）。

## P2 · 远程控制设置与执行器（G5）

- [ ] 配置域 `remote_control`（对齐 WPF `RemoteControl`，加密字段随配置落盘）：`get_task_endpoint_uri`、`report_status_uri`、`user_identity`、`device_identity`、`poll_interval_ms`；API `GET/PUT /api/config` 脱敏或掩码返回凭据。
- [ ] 执行器：按既有方向（原 [003](003-backlog.md) P2 条目）改轮询为 WS/HTTP 推送前，先明确协议兼容（WPF 拉任务/上报状态为自定义 HTTP JSON）；实现顺序/即时任务队列、任务 ID 绑定（与 [011](011-taskqueue-parity.md) P2.5 执行记录、Award 月度兑换/远程控制回写联动）、运行前清理上一轮任务状态、错误状态上报；全部出站经 [015](archive/015-outbound-http-queue.md) `HttpQueue`，网络失败退避与日志脱敏。
- [ ] 前端设置页「远程控制」分区与连接/开关状态展示；安全提示（远程端点凭据、远程触发任务范围）。

**验收**：配置保存/回读（凭据脱敏）；假服务端可拉取任务并启动队列、状态上报包含任务结果；顺序/即时队列与运行态互斥正确；无效 URL 不启动轮询；断网重试不影响本地队列。

## P2 · 成就系统（G6）

- [ ] 先决策：移植 WPF 成就系统（`AchievementTrackerHelper`、`AchievementListDialogView`、成就配置/弹窗/备份恢复/解锁联动）还是列为非目标；若移植：
  - 数据模型与持久化（进度/解锁时间/自定义数据/隐藏/稀有/阶段，独立文件于数据目录，损坏备份策略）；
  - 触发点覆盖（任务完成/次数/配置/定时/热键/工具箱/公告等，按可维护子集优先，避免在 core 回调线程做重逻辑）；
  - 前端成就列表（分类/搜索/筛选/进度/稀有样式）、解锁弹窗（可关闭/自动关闭配置）、成就设置分区（备份/恢复/解锁/锁定）；
  - i18n 键抽取与 WPF 对齐（`Achievement.*`）。
- [ ] 若不移植：在 [003](003-backlog.md) 显式记录非目标并删除相关引用（[012](012-subtask-log-parity.md)/[013](013-task-settings-linkage.md) 中仅作为非目标提及处保留说明）。

**验收**：仅立项后定义；最低要求为决策记录明确。

## P2 · 问题反馈 / 关于 / 公告（G7）

- [ ] **问题反馈**：对齐 WPF `IssueReport`——打开 debug/reports 目录（Web 无本地目录时提供下载/列目录替代或标注 desktop-only）、清图片缓存（仅删除 `cache/`/`debug/` 下 jpg/jpeg/png，保留目录结构）、生成支持包 zip（config/resource 定制文件/debug/cache 复制、20MB 分卷、更新凭据脱敏 `RedactUpdateCredentials`，写 `reports/`）；支持包生成由 daemon 执行，需限制路径遍历/磁盘配额/运行中 CPU 占用，并提供下载链接或进度事件；帮助/Issue 外链。
- [ ] **关于**：版本信息（webui/core/resource/build time）、官网/GitHub/QQ 群等链接、许可证/归属信息（关联 [003](003-backlog.md) 许可证决策）。
- [ ] **公告**：拉取/缓存/展示 WPF 同款公告（经 [015](archive/015-outbound-http-queue.md) HttpClient，失败回落缓存），支持「不再提醒此公告」「不再显示公告」配置；公告读取不阻塞启动；同时保留 [003](003-backlog.md) 的公告/更新关系说明。

**验收**：支持包生成包含预期文件且更新凭据已脱敏、不泄露 token；清缓存只删目标图片；关于信息准确；公告离线可回退缓存、开关状态持久化。

## P2 · 性能设置 / GPU / OCR 兼容测试（G8）

- [ ] 调研[架构说明](001-architecture.md)与[共享库装载检查](022-library-loading-checks.md)所需的 core/desktop 能力：GPU 枚举与不推荐/禁用标注（WPF `GpuOption`）、系统默认 GPU/`AllowDeprecatedGpu`、推理后端 Auto/DirectML/WebGPU、`IgnoreBadModulesAndUseSoftwareRendering`、离线 OCR 兼容性测试（进度/结论/详情/建议/取消）。
- [ ] 配置域 `gui.performance`（对齐 WPF `Performance`：`use_gpu`、`gpu_description`、`gpu_instance_path`、`allow_deprecated_gpu`、`ignore_bad_modules_and_use_software_rendering`、`backend`）；平台/运行时能力探测结果经 API 返回，前端设置页「性能」分区按能力展示；改动需重启生效时明确提示。
- [ ] 测试任务（OCR 兼容测试）走 daemon 调度/取消与进度事件，不复用任务队列运行态或明确隔离语义；结果仅保留当前会话/有限持久化。
- [ ] 若不支持（Linux/macOS 或 core 无接口）：设置页只读展示/隐藏并说明原因，写入 [003](003-backlog.md) 平台 backlog。

**验收**：Linux 当前可先给出降级界面与配置读写；Windows 上 GPU/后端/软件渲染选项生效（需 restart 提示）且 OCR 测试可运行/取消/展示结论。

## P3 · 界面个性化 / 背景 / 主题 / 窗口 / 本地化扩展（G9）

- [ ] **界面/窗口设置**（对齐 WPF `Gui`/`SettingsView`）：暗色模式「跟随系统」（当前 mode-watcher 可评估）、日志时间格式、卡片日志/文本日志切换与缩略图数量、标题栏显示项/滚动、过渡速度、隐藏悬停操作按钮、任务勾选反选/清空模式（`InverseClearMode`/`TaskQueueInverseMode` 等，注意 [011](011-taskqueue-parity.md) P1.3 已裁决不移植三态启用的部分）、窗口位置记忆、最小化到托盘；为 [024](archive/024-sdl3-tray.md) 已实现的 `gui.close_to_tray` 增加开关（默认关闭，下次启动桌面壳生效）。
- [ ] **背景与主题**：背景图（路径/上传？Web 安全与远程访问下需限制）、透明度/模糊/拉伸；莫奈取色（自动从背景提取/自定义颜色/保持中性色）；交互式动态背景（与 [017](017-toolbox-parity.md) 牛牛币商城商品绑定）；WPF `Background`/Monet 字段映射到配置 `gui.appearance`（同步 [001](001-architecture.md)）。
- [ ] **本地化扩展**：`OperNameLanguage`（干员名语言模式）与界面语言/干员名语言分离；WPF 5 语言（zh-cn/zh-tw/en-us/ja-jp/ko-kr）是否扩展超出 D21 首发范围——需在 [000](000-overview.md)/[003](003-backlog.md) 单开决策，不默认扩充。
- [ ] **首次引导 Guide**：WPF 现为多步引导（步骤条、沙盒任务/定时沙盒、性能设置步骤、用户协议确认、设置能力解锁、引导版本迁移 `GuideTutorialVersion`）；Web 版可拆为轻量引导（首次打开提示/关键页面引导/可跳过/可重置），与 [017](017-toolbox-parity.md) 教程关区分（教程关是工具页互动关卡，不是首次引导）；若暂不做，写入 [003](003-backlog.md) 非目标/backlog。
- [ ] **非目标明确化**：WPF 专属的醉酒/彩蛋、截图演示模式、WPF 文件对话框、窗口像素级布局等不移植并在 [003](003-backlog.md) 记录；防止后续再作为缺口反复提出。

**验收**：仅立项后定义；每个 P3 项需有独立可验收子集；背景/主题在桌面与远程浏览器均不破坏可读性与安全边界。

## 配置 / API / 测试变更面（动工前同步 [001](001-architecture.md)）

- **配置 schema**：按域新增 `startup`、`game.runtime`、`notifications`、`third_party` 扩展、`remote_control`、`gui.performance`、`gui.appearance`/`gui.ui`、`gui.setting_*`、配置档案布局（`configurations`/profiles）——逐项分阶段同步 [001](001-architecture.md) 的 schema、版本与迁移策略；凭据字段统一加密/脱敏规范。
- **API**：设置/档案管理端点、通知测试端点、支持包生成/下载/清缓存端点、公告/关于端点、性能探测/OCR 测试进度端点；全部继续遵循 code 化错误体与 401/token 模型。
- **后台任务**：脚本/外部 HTTP/停滞计时/OCR 测试均不得在 core 回调线程执行；出站走 [015](archive/015-outbound-http-queue.md)；进程间/线程生命周期由 `app` 组合根管理并纳入停机顺序。
- **测试**：doctest 覆盖配置校验/迁移、通知策略触发、停滞检测计时、支持包脱敏、脚本策略门控；前端以无头冒烟为主。

## 非目标 / 有意取舍

- 不移植 WPF 的窗口布局细节、WPF 控件库样式、桌面专属动画/彩蛋（除非单独立项）。
- 不把「设置页所有 WPF 字段」当作必做清单：本文按域名分级，P3 与平台相关项可显式放弃。
- 连接设置细节不在此文（[004](004-connection-settings.md)）；任务队列/后处理/定时器执行细节不在此文（[011](011-taskqueue-parity.md)）；更新设置在 [020](020-update-parity.md)；日报在 [019](019-daily-report.md)。
