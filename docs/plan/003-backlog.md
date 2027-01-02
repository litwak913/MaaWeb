# 003 · Backlog（P1 / P2）、独立计划索引与显式非目标

> MVP（见 [002](002-mvp.md)）之外的一切。入列不承诺排期；动工前先把条目移入 [002](002-mvp.md) 立验收标准。

## 独立计划与归档

各计划保留原编号。已完成的实现和验收记录见 [archive/](archive/)，现行契约以 [001](001-architecture.md) 为准。

| 主题 | 现行计划与待办 | 已归档 |
| --- | --- | --- |
| MVP | [002 里程碑](002-mvp.md) · 真机验证、M4 平台验收与 M5 | [M0–M3 与 M4 已完成项](archive/002-mvp-completed.md)、[M3 前端](archive/005-m3-frontend.md)、[024 SDL3 托盘](archive/024-sdl3-tray.md) |
| 连接设置 | [004](004-connection-settings.md) · C2–C4 截图测试、结构化 extras、模拟器探测、Win32/PC 与重连 | [C1 表单与配置](archive/004-connection-settings-c1.md) |
| 一键长草 | [011](011-taskqueue-parity.md) · 表单、执行记录、后处理、定时任务及剩余任务类型 | [日志、队列操作和已实现表单](archive/011-taskqueue-parity-completed.md) |
| 日志展示 | [012](012-subtask-log-parity.md) · P2.3 作战上下文 | [核心六链、掉落和公招详情](archive/012-subtask-log-parity-completed.md) |
| 任务与设置联动 | [013](013-task-settings-linkage.md) · S3–S4 第三方上报与客户端适配 | [全局客户端、开始唤醒等](archive/013-task-settings-linkage-completed.md) |
| 资源与数据 | [023 资源接口（二）](023-resource-data-api-parity.md) · 动态小游戏、肉鸽候选数据 | [014 关卡与活动](archive/014-resource-data-api.md)、[023 基建方案](archive/023-resource-data-api-parity-infrast.md) |
| 出站 HTTP | [macOS 验证](#平台与分发) | [015 传输、队列与第三方上报](archive/015-outbound-http-queue.md) |
| Copilot | [016](016-copilot-parity.md) · 作业库、协议与编队辅助 | [P0 单作业](archive/016-copilot-parity-p0.md) |
| 工具箱 | [017](017-toolbox-parity.md) · 公招与干员识别页面、小游戏、抽卡及监控等 | [路由、结果回流和仓库识别](archive/017-toolbox-parity-completed.md) |
| 全局设置与运行时 | [018](018-global-settings-parity.md) · 配置管理、启动、脚本、通知、第三方服务、远程控制、成就、反馈、性能及界面 | — |
| 作战日报 | [019](019-daily-report.md) · 采集、存储与展示 | — |
| 更新与版本管理 | [020](020-update-parity.md) · 资源更新器 P1、webui 自更新 P2 | — |
| 共享库装载 | [022](022-library-loading-checks.md) · 装载诊断、依赖与启动检查 | [已有检查与 Linux 验证](archive/022-library-loading-checks-completed.md) |
| webui 重构 | [023 第二轮重构](023-refactor-2.md) · C11–C15、T4、D1–D4 | [021 第一轮](archive/021-refactor-1.md)、[第二轮 C10 与 T1–T3](archive/023-refactor-2-completed.md) |
| 触屏拖拽 | [025](025-dnd-kit-sortable.md) · dnd-kit 排序与验证 | — |
| 任务表单审计 | [026](026-task-form-gap-audit.md) · 各任务缺口与建议优先级 | [P1.3、P1.4、P1.7 与对齐摘要](archive/026-task-form-gap-audit-closed.md) |
| 日程内核 | [027](027-schedule-kernel.md) · M5 决策、记录与预览，代码待实施 | [文档同步](archive/027-schedule-kernel-docs.md) |

以下只列尚未被独立计划覆盖的条目。

## P1

### 平台与分发

- **Linux 桌面达标**：桌面壳托盘由 [000](000-overview.md) D24 的 SDL3 统一承担（GTK3 动态加载 libayatana-appindicator3 或 libappindicator3，见 [024](archive/024-sdl3-tray.md)），不再另建 win32/gtk/mac 三套原生托盘或第二套 libappindicator 抽象；KDE 原生支持，GNOME 需 AppIndicator/SNI 扩展，无 watcher、Host 或本进程托盘项时恢复窗口并禁用隐藏。本机系统通知（libnotify，或 [018](018-global-settings-parity.md) G3 统一的壳侧 provider）与 XDG autostart 按平台能力补齐；整体降级链参考 MAAUnified `Platform/`，与 018 启动设置/通知模块对接。
- **macOS 支持**：WKWebView、托盘（优先复用 D24 SDL 托盘实现并验证 `NSStatusItem` 交互，未达标前保留原生实现回退）、UserNotifications（非 `.app` bundle 不支持，必须显式降级而非伪装成功；注意 `MAA_PLATFORM_ENABLE_MAC_STATUS_ITEM` 先例仅作交互参考）。
- [ ] macOS 构建与 TLS 信任链验证。参照 [015 的 Linux 和 Windows 验证记录](archive/015-outbound-http-queue.md#测试清单)。
- **托盘后续**：补正式图标。KDE 实机验收和慢装载复测见 [002 M4](002-mvp.md#m4--desktop-壳--copilot)，关窗常驻设置入口见 [018](018-global-settings-parity.md)。

### 功能补齐

- **全局热键**（ShowGui / LinkStart 两动作即可起步；WPF 当前也只有这两个动作，快捷键设置与 [018](018-global-settings-parity.md) 设置页壳层一起挂载）。
- **移动端 Web 体验**：窄屏布局、常驻刷新策略（远程访问场景的主用端）。
- **多客户端类型资源切换**：CN / 全球服资源重载（`AsstLoadResource` 切换路径；与 [013](013-task-settings-linkage.md) S4、[020](020-update-parity.md) 资源更新器及 PC `platform_diff/global/<client>/resource` 加载规则对齐）。

### 工程质量

- **日志回放**：WS 断线重连时按事件 id 补发。当前重连后拉取状态快照，日志清空重记，见[事件流与前端同步](001-architecture.md)。
- **仓库整体许可证决策**：vendor 的 MAA 头文件已标注 AGPL-3.0 归属（`webui/include/core/asst/`），发布前需确定 MaaWeb 自身许可证并补 LICENSE 文件。

> 连接设置页对齐、结构化 extras、模拟器探测、Win32 连接等见 [004](004-connection-settings.md)；长草页缺口见 [011](011-taskqueue-parity.md)；资源接口契约见 [001](001-architecture.md)；工具箱见 [017](017-toolbox-parity.md)；设置域见 [018](018-global-settings-parity.md)；日报见 [019](019-daily-report.md)；资源更新器见 [020](020-update-parity.md)。
> 出站数据源补充（014，2026-12-30 落地）：`StageActivitySource` 仅从 `https://api.maa.plus/.../gui/StageActivityV2.json`（备用 `api2.maa.plus`）拉取活动时效 JSON 到 `cache/gui/`，经 D23 的 `net::HttpTransport` 直连（带 ETag/304 与失败缓存回落）；这属于数据接口而非被排除的资源包下载/解压更新器。后续 `miniGame` 接口复用同一 `StageActivitySource` 缓存模型。

> [015 出站 HTTP](archive/015-outbound-http-queue.md) 已完成。外部通知、远程控制状态上报复用 `net::HttpQueue`。拉取任务等需要立即响应的请求使用 `net::HttpTransport` / `CurlHttpClient`。

## P2

- **Overlay 悬浮窗**：Windows 置顶小窗，走独立轻页面 + click-through（不因 D24 改由 SDL 窗口托管 WebView：优先 webview 自建小窗 + Win32 置顶/穿透样式与 WebView2 透明背景/hit-test 配置；若未来改 SDL 原生自绘 HUD 需额外字体方案并重开 D24/D6 决策，且 Wayland 不支持任意置顶/顶层坐标定位，仍需按平台降级）。
- **多用户/多实例**：多个 MaaCore 实例的会话模型（当前架构单实例单 owner）。
- **前端测试**（组件层，Svelte testing library）。
- **平台专属彩蛋/界面长尾**：若 [018](018-global-settings-parity.md) P3 中未移植的界面个性化/彩蛋能力经评估后仍想保留，单独在此登记，不散落在代码注释里。

> webui 自更新（[020](020-update-parity.md) P2）、外部通知渠道/远程控制/防睡眠/成就/反馈等已归 [018](018-global-settings-parity.md) 或 [020](020-update-parity.md)，不在此重复。

## 显式非目标（不做，除非决策记录重开）

- **SSR / 服务端渲染 HTML**（D4）。
- **与 MaaWpfGui 配置双向同步**（只做单向导入，D10；导入器归 [018](018-global-settings-parity.md)）。
- **MaaFramework（通用框架）支持**：本项目绑定 `Asst*` API，不做 `Maa*` 抽象。
- **MaaCore 源码纳入构建树**（D11/D13：预编译产物 + 运行时加载）。
- **用户账号体系 / HTTPS**：token + 局域网明文即为设计水位（D15）。
- **32 位平台**。
- **全功能对齐 MaaWpfGui**：差异化的核心闭环优先（D1）；各独立计划内的非目标按其文档执行。
- **WPF 专属桌面细节**：WPF 控件库视觉/窗口像素布局、WPF 文件选择对话框、截图演示模式、醉酒/彩蛋等（除非单独立项）。
