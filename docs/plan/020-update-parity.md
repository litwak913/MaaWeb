# 020 · 更新与版本管理对齐计划（对标 MaaWpfGui）

> 基准：`MaaWpfGui/ViewModels/UserControl/Settings/VersionUpdateSettingsUserControlModel.cs`、`Views/UserControl/Settings/VersionUpdateSettingsUserControl.xaml`、`Views/Dialogs/VersionUpdateDialogView.xaml`、`Configuration/Global/Update.cs`、`Models/ResourceUpdater.cs`、`Helper/GitHubUpdateHelper.cs`、`Helper/MirrorChyanUpdateHelper.cs`、`Services/RemoteControl` 无关、`Services/PendingUpdateApplier.cs`、`Services/ResourceIntegrityChecker.cs`、`Main/AsstProxy.cs`（资源加载/平台差异）。
> 现状：[000](000-overview.md) 决策 D14「MVP 不做任何更新器」。[003](003-backlog.md) 将资源更新器列为 P1、webui 自更新列为 P2。daemon 尚无更新配置域和版本探测、下载、应用实现。出站请求可复用 [015](archive/015-outbound-http-queue.md) 的 `net::HttpTransport` / `net::CurlHttpClient`（libcurl，统一 TLS/代理/重定向/响应限制）。
> 关联：[D14/D11](000-overview.md)、[配置/数据目录/进程拓扑](001-architecture.md)、[backlog](003-backlog.md)、[连接启动/项目路径](004-connection-settings.md)、[客户端类型/资源加载](013-task-settings-linkage.md)、[出站 HTTP](archive/015-outbound-http-queue.md)、[设置页壳层/公告/支持包](018-global-settings-parity.md)。
> 性质：更新能力独立计划，保留 D14（不阻塞 MVP）；按 P1/P2 分期。既有决策不变，若引入后台常驻更新检查/自更新替换二进制需在 [001](001-architecture.md) 记录停机/重启语义。

## 优先级总表

| 优先级 | 主题 | 主要改动面 | 说明 |
| --- | --- | --- | --- |
| **P1** | 更新设置域 + 版本信息 + 更新检查 UI | daemon 配置/API + 前端 + [015](archive/015-outbound-http-queue.md) | 只读探测/提示，不自动替换 |
| **P1** | 资源更新器（core + resource） | daemon + [015](archive/015-outbound-http-queue.md) + 文件完整/原子替换 | [003](003-backlog.md) 原 P1 条目，对齐 MirrorChyan/GitHub 资源更新 |
| **P2** | webui 自更新（下载/校验/替换/重启） | daemon/entry + 平台进程控制 + [015](archive/015-outbound-http-queue.md) | [003](003-backlog.md) 原 P2；需明确崩溃安全/文件占用策略 |
| **P2** | 更新 UX 完善：变更日志、下载进度/控制台、pending 应用、文件占用检测 | 前端 + desktop/平台 | 对齐 WPF 更新体验 |

## P1 · 更新设置、版本信息与检查

- [ ] **配置域**（同步 [001](001-architecture.md)，命名建议 `update`）：对齐 WPF `Update` 字段：`version_type`（stable/beta/nightly；nightly 需额外确认/开关）、`allow_nightly_updates`、`update_source`（github/mirrorchyan）、`check_on_startup`、`check_on_schedule`、`auto_download_update_package`、`auto_install_update_package`、`proxy`/`proxy_type`（http/socks5）、`show_updater_progress`、通知/提示状态；凭据 `github_token`（含过期时间）、`mirrorchyan_cdk`（含过期时间）按 [018](018-global-settings-parity.md) 加密/脱敏规范存储，不写入普通日志/GET 明文。
- [ ] **版本信息**：`GET /api/version` 或扩展 `/api/status` 返回 webui 版本、core 版本/装载路径、resource 版本/构建时间、数据版本/资源日期、平台信息；前端「关于/更新」设置区展示（与 [018](018-global-settings-parity.md) 关于页数据一致）；对比 WPF `UiVersion/CoreVersion/BuildDateTime/ResourceVersion`。
- [ ] **更新检查**：经 [015](archive/015-outbound-http-queue.md) `net::HttpClient` 请求 GitHub Releases / MirrorChyan API（按配置源、通道与凭据，处理 ETag/限流/网络错误/版本比较/低于当前版本忽略/预发布通道规则）；启动检查和定时检查（启动检查失败不阻塞 daemon；后台线程执行并限频）；结果落状态并经 WS/查询返回，不自动重启/替换。
- [ ] **镜像/代理**：支持自定义代理（HTTP/SOCKS5）供更新请求使用（[015](archive/015-outbound-http-queue.md) HttpClient 需传递代理配置，不能只全局环境变量）；更新源切换与凭据变更触发重新检查/失效旧凭据（对齐 WPF `QueueCredentialUpdate` 行为）。
- [ ] **测试**：本地假 HTTP 服务验证版本解析、通道过滤、版本比较、凭据脱敏、错误码（网络/鉴权/限流/无更新）；前端表单/状态展示冒烟。

**验收**：设置保存/回读与凭据脱敏；无网/403/限流有可区分错误提示且不影响主功能；检查到新版本可展示版本号/发布时间/更新说明与操作入口；关闭自动检查时无后台网络请求。

## P1 · 资源更新器（core + resource）

- [ ] **范围**：探测并更新 core 发布包与 `resource/`（对齐 WPF `ResourceUpdater`/镜像源）；本期不做 webui 自身二进制替换（归 P2）；保留 D11「core 获取不做下载器」的 MVP 决策已在当前阶段结束后的 P1 放开，需在 [003](003-backlog.md)/[000](000-overview.md) 同步说明（或仅作为下载已选更新源，不改变默认首次获取流程）。
- [ ] **安全与原子性**：下载到临时目录（限制大小/超时/取消）、校验（哈希/签名/资源完整性 `ResourceIntegrityChecker` 语义，至少校验压缩包完整性并保留 `.bak` 回滚）、路径遍历防护（zip-slip）、替换前停止/检查任务运行态与 core 句柄（Native 不 dlclose，资源重载/重启策略需与 [001](001-architecture.md) 的 core 生命周期对齐）；失败保留旧版本并清理临时文件。
- [ ] **来源与凭据**：GitHub Releases + MirrorChyan（CDK/通道），复用本文 P1 配置与 [015](archive/015-outbound-http-queue.md) HttpClient；修复更新/资源差异对的平台后缀（对齐 WPF 平台差异资源加载，外服 PC 资源见 [013](013-task-settings-linkage.md) S4/已 pull 变更 `platform_diff/PC/global/<client>/resource`）。
- [ ] **API/状态**：更新任务状态（idle/checking/downloading/verifying/applying/error）查询或 WS 事件；下载进度/取消；与 [011](011-taskqueue-parity.md) 运行态互斥规则（运行中禁止替换资源/core，或明确排队到空闲）；重启要求提示。
- [ ] **测试**：假服务端分块/断开/校验失败/路径穿越/磁盘满场景；资源版本切换后 core 重载/重启验收（native 房门冒烟）。

**验收**：能检查并更新 resource/core 到假发布源，校验失败回滚且旧文件完整；运行中更新被拒/排队并有明确状态；MirrorChyan CDK 错误/过期提示正确；不泄露凭据。

## P2 · webui 自更新

- [ ] **替换策略**：对齐 WPF `PendingUpdateApplier`/`MaaUpdater`/`MaaAppHostStub` 思路但按 MaaWeb 双进程拓扑（D3）设计：daemon 下载/校验新二进制并落 pending 标记/临时文件 → 退出时或明确「立即重启」由 entry/壳协调替换（Windows 运行中 exe 不可覆盖需 rename/延迟替换/Restart Manager 或 helper；Linux/macOS 原子替换）；壳与 daemon 版本不一致/检测已有 daemon 的兼容策略、失败回滚、完整性校验（哈希/签名）；防更新死循环/损坏配置。
- [ ] **重启与文件占用**：Windows 文件占用检测/占用进程提示（对齐最新 WPF Restart Manager 行为：`ErrorDialogView` 展示占用软件与 PID，但 Web/跨平台尽量给可操作提示）；更新后 `--skip-startup-auto-run` 等启动跳过逻辑与 [018](018-global-settings-parity.md) 启动设置联动；升级后配置迁移版本（[001](001-architecture.md)）。
- [ ] **权限与分发**：写安装目录权限不足时的提示/手动下载路径；便携/安装形态差异（当前单二进制分发，更新器不引入额外运行时）；Linux 包管理器安装场景的降级提示。
- [ ] **安全**：只接受 HTTPS + 已校验发布源/签名；镜像 CDK 加密存储；下载内容不执行任意脚本；更新日志脱敏。

**验收**：在隔离目录用假发布源完成一次自更新（替换→重启→版本号变化），中断/校验失败可回滚且旧版本仍可启动；运行中壳/daemon 文件占用场景有提示而无半替换损坏；已有 daemon 被探测时不会覆盖冲突。

## P2 · 更新 UX 完善

- [ ] **更新弹窗/设置页**：新版本提示（当前/最新版本、通道、来源、发布时间、更新说明/变更日志 Markdown 渲染、下载按钮/进度/取消、立即安装/稍后/跳过此版本）；对齐 WPF `VersionUpdateDialogView` 核心语义但不复制桌面窗口细节。
- [ ] **下载控制台/进度**：WPF `ShowUpdaterConsole`/`ShowUpdaterProgress` 在 Web 中以可折叠日志/进度条替代，输出脱敏；断点/重试策略按 [015](archive/015-outbound-http-queue.md) 能力裁剪。
- [ ] **公告与更新**：更新公告/变更日志可复用 [018](018-global-settings-parity.md) 公告模块（公告拉取缓存）避免两套；检查更新失败不反复弹窗；`do_not_show_update`/跳过版本配置。
- [ ] **测试/冒烟**：Stub/假发布源端到端 UI 冒烟；无头浏览器验证进度/取消/错误状态。

**验收**：假更新流从前端可完整走通检查→展示→下载→应用/重启（或提示手动）；错误/取消状态正确；设置页与关于页版本信息一致。

## 配置 / API / 测试变更面（动工前同步 [001](001-architecture.md)）

- **配置**：`update` 域及凭据加密/脱敏规范；版本类型/通道字段需兼容未来新增；`--config` 与档案（[018](018-global-settings-parity.md) 配置管理）切换时凭据/代理归属需一致。
- **API/WS**：版本信息、检查更新、下载/应用/取消、状态事件端点；错误码 code 化；鉴权沿用 `/api` 规则；下载任务纳入停机顺序与运行态互斥。
- **进程/平台**：entry/desktop 自更新替换与重启协议、文件占用策略、数据/配置目录所有权（[001](001-architecture.md) 数据根目录）。
- **测试**：doctest 覆盖版本比较/通道过滤/凭据脱敏/资源包校验与回滚/临时目录清理；本地假 HTTP 服务与隔离目录端到端测试；不依赖真实外网。

## 非目标 / 有意取舍

- 不在 MVP 阶段启用（保留 D14）；不实现 WPF 的 Wine/Windows 专属安装器细节。
- 不做增量差分更新/断点续传（首版整包下载可接受，除非源提供且成本低）。
- 不做多版本并存/复杂回滚界面（仅保留最近一次回滚副本与错误提示）。
- 不自动静默自更新（必须用户确认或明确配置自动安装并在空闲时执行，且受平台约束）；公告/文档链接不在离线时阻塞更新检查。
