# 003 · Backlog（P1 / P2）与显式非目标

> MVP（见 002）之外的一切。入列不承诺排期；动工前先把条目移入 002 立验收标准。

## P1

### 平台与分发

- **Linux 桌面达标**：WebKitGTK 托盘（AppIndicator/SNI）、libnotify 通知、XDG autostart；降级链参考 MAAUnified `Platform/`。
- **macOS 支持**：WKWebView、NSStatusItem（注意 MAAUnified 需 `MAA_PLATFORM_ENABLE_MAC_STATUS_ITEM` 的先例）。
- **MirrorChyan/GitHub 资源更新器**：core 与 resource 版本探测 + 更新（参考 `MaaMacGui/Utils/MirrorChyan.swift`、`MaaWpfGui/Helper/MirrorChyanUpdateHelper.cs`）。webui 自身二进制更新不做（P2）。

### 功能补齐

- **一键长草页对齐 WpfGui**：缺口盘点与优先级（P0 日志/状态 → P1 队列交互 → P2 表单完整度 → P3 后处理/定时/剩余任务类型）见 `011-taskqueue-parity.md`；本文件中与长草页重叠的条目（定时任务、工具箱资源接口等）以 011 的拆分与优先级为准，不重复立项。
- **Roguelike 分队下拉**：`squad` 取值随 `theme` 联动（MVP Q12 为文本输入 + placeholder，后续随 011 P3.3 完整表单升级）。
- **Fight 关卡清单随资源热更**：移除前端硬编码 `STAGE_GROUPS`，接入完整关卡清单与开放/过期状态（见 `011-taskqueue-parity.md` P2.3 / P2.0）。
- **WPF 配置只读导入器**：`gui.json` / `gui.new.json` → `maaweb.json`，一次性导入（照抄 MAAUnified `GuiJsonConfigImporter` 模式；存在 maaweb.json 时不读旧文件）。
- **定时任务**：计划时间执行队列（参考 `MaaWpfGui` TimerSettings + PostAction）。
- **工具箱**：牛牛监控已于 `/tools/peep` 落地（对齐 WPF Toolbox 六 Tab 布局，仅监控可用；停止/离开页面不联动任务）；剩余公招识别（RecruitStartCalc）、牛牛抽卡、仓库/干员识别快照页与牛杂。
- **Win32 窗口连接**：`AsstAsyncAttachWindow` + 截图/输入方法枚举选择（`AsstWin32ScreencapMethodEnum` / `AsstWin32InputMethodEnum`）；连接页 PC 模式对齐计划见 `004-connection-settings.md` C3。
- **全局热键**（ShowGui / LinkStart 两动作即可起步）。
- **移动端 Web 体验**：窄屏布局、常驻刷新策略（远程访问场景的主用端）。
- **多客户端类型资源切换**：CN / 全球服资源重载（`AsstLoadResource` 切换路径）。

### 工程质量

- 连接设置页对齐（`004-connection-settings.md` C1–C4）：ConnectConfig 下拉、地址历史与规范化、高级选项、触控模式确认、运行中锁定、结构化 extras 表单等；C2 的截图测试/预览归属连接页，不在本文件另立条目。
- 连接管理增强：模拟器探测（进程枚举参考 `MaaWpfGui/Helper/EmulatorHelper.cs`；计划见 004 C3）。
- `AsstSetConnectionExtras`：底层透传通道已随 M2 落地（`POST /api/connect` 的 `extras` 对象，适配器校验）；剩余的 MuMu / 雷电 / ModAvd 结构化参数表单与预设见 004 C2/C3。
- 日志回放：WS 断线重连时按事件 id 补发（现为快照覆盖 + M3 日志流重连清空重记；本条目保持单列，见 009/010 说明）。
- **仓库整体许可证决策**：vendor 的 MAA 头文件为 AGPL-3.0 文本（`webui/include/core/asst/`），发布形态（含嵌入前端产物）前需定 MaaWeb 自身许可证并补 LICENSE 文件（M2 轮 Q11a：归属标注先行，决策单开）。

## P2

- webui 自更新（替换二进制 + 重启，参考 MaaUpdater / MaaAppHostStub 的完整性检查思路）。
- 外部通知渠道（SMTP / Telegram / Discord / Bark…；对齐 `MaaWpfGui/Services/ExternalNotification/` 的 provider 接口形态）。
- Overlay 悬浮窗（Windows 置顶小窗，走独立轻页面 + click-through）。
- 远程控制增强：任务下发 API（对齐 WPF RemoteControlService，但改轮询为 WS 推送）。
- 多用户/多实例：多个 MaaCore 实例的会话模型（当前架构单实例单 owner）。
- 防睡眠 / 关机 / 游戏静音（Windows 电源管理一组）。
- 前端测试（组件层，Svelte testing library）。

## 显式非目标（不做，除非决策记录重开）

- **SSR / 服务端渲染 HTML**（D4）。
- **与 MaaWpfGui 配置双向同步**（只做单向导入，D10）。
- **MaaFramework（通用框架）支持**：本项目绑定 `Asst*` API，不做 `Maa*` 抽象。
- **MaaCore 源码纳入构建树**（D11/D13：预编译产物 + 运行时加载）。
- **用户账号体系 / HTTPS**：token + 局域网明文即为设计水位（D15）。
- **32 位平台**。
- **全功能对齐 MaaWpfGui**：差异化的核心闭环优先（D1）。
