# 000 · 总览与决策记录

> MaaWeb 立项文档。本文回答"为什么是这个项目、为什么是这个架构"。
> 状态：M0–M3 已完成，M4 进行中。剩余 Native 真机验证与桌面壳、Copilot 进度见 [MVP 里程碑](002-mvp.md)。

## 背景

MAA 的 GUI 前端现状割裂、功能不一：

| 前端 | 技术 | 状态 |
| --- | --- | --- |
| MaaWpfGui | C# WPF（Windows，经 Wine 桥可跑 Linux） | 正统、功能最全 |
| MAAUnified | C# Avalonia | 社区统一前端，连接/任务队列/Start-Stop 状态机/Copilot 仍 InProgress |
| MaaMacGui | Swift/SwiftUI | macOS 原生 |
| maa-cli | Rust | 无头前端 + MaaCore 安装器 |

每个前端各自维护一套 MaaCore 绑定（P/Invoke / 手写符号解析 / Swift module / Rust FFI）与一套配置 schema，同一功能四种实现、四种 bug。

## 定位

MaaWeb 以 **C++ + Web** 两种语言收敛全部前端职责：

1. **Web 原生**：webui 是独立 HTTP/WS 服务。desktop 壳与任意浏览器同等访问 → 远程访问（局域网手机控制电脑上的 MAA）是架构的第一性产物，非附加功能。这是 WPF/Avalonia 给不了、也是 MaaWeb 存在的理由。
2. **与 core 零胶水**：与 MaaCore 同语言同 ABI，直接消费 `Asst*` C API（`include/AsstCaller.h`），无绑定层。
3. **体积轻**：系统 WebView（zserge-webview），无运行时捆绑。

与 MAAUnified 的关系：**不竞争全功能对齐**。MaaWeb 的胜负手是把核心闭环（连接 → 任务队列 → Start/Stop → 实时日志）先做到稳定，并给出 Web 差异化。将来合并进 MAA 主线是远期话题，接口按可合并设计（干净分层、配置可导入）。

## MVP 范围

- 连接（仅 ADB 路线；Win32 窗口连接不进首批）
- 任务队列编辑与执行
- Start / Stop / 实时日志流
- 基础设置（连接参数、客户端类型）
- **Copilot 自动战斗**（作业 JSON 粘贴/导入 + 执行）

## 显式非目标

- SSR / 服务端渲染 HTML（已砍掉，见决策 D4）
- MaaWpfGui 全功能对齐（Overlay、外部通知十件套、防睡眠、远程控制轮询 → P1+）
- 任何更新器（资源更新 P1、自更新 P2）
- 32 位平台
- 与 MaaWpfGui 配置双向同步（只做单向只读导入，P1）

## 决策记录

| # | 决策 | 结论 | 关键理由 |
| --- | --- | --- | --- |
| D1 | 项目定位 | 立项验证；差异化 = Web 原生 + 零胶水 + 轻 | MAAUnified 已存在，必须有明确胜负手 |
| D2 | 平台顺序 | Windows 优先，Linux/macOS 第二 | 用户基本盘；ADB 生态最成熟 |
| D3 | 进程拓扑 | `MaaWeb` 默认复用或启动后台 `MaaWeb --no-gui` 后开窗；`--no-gui` 在本进程运行 daemon。当前两种模式均加载 `MaaWebUI` 和 `MaaWebDesktop`。壳仅通过 HTTP/WS 访问 daemon：通配监听映射到回环，显式非回环 host 按原地址携 token 连接 | 一个可执行文件，壳与 daemon 分进程隔离崩溃。按模式加载共享库留给[库加载计划](022-library-loading-checks.md) |
| D4 | SSR | 砍掉。webui 只做静态文件 + REST/WS，TS 全权渲染 | 本地 WebView 场景 SSR 零收益；双渲染栈是维护负债 |
| D5 | 模板引擎 | 删除 mstch（M0 已从 `vcpkg.json` 移除） | D4 的推论 |
| D6 | 前端栈 | Svelte 5 + Vite + TypeScript，单一渲染栈 | 轻量、反应式适合事件流 UI |
| D7 | 通信 | REST + WebSocket，全部由 cpp-httplib 提供（v0.71+ 已含服务端 WS） | 单依赖包揽三职；可 curl/wscat 调试；浏览器可开发 |
| D8 | WebView | zserge-webview（WebView2 / WebKitGTK / WKWebView） | 轻、系统原生、纯 C++ 生态；代价（per-platform 集成、devtools 手动开）已接受 |
| D9 | MaaCore 集成 | 进程内 + 运行时 `dlopen`/`LoadLibrary`；`MaaCoreAdapter` 接口 + Stub 实现 | 社区清一色运行时加载；core 可独立更换无需重编 |
| D10 | 配置 | 新 schema `config/maaweb.json`（带版本号）；WPF `gui.json`/`gui.new.json` 只读导入器列 P1 | 照抄 MAAUnified 先例（`avalonia.json` 模式） |
| D11 | core 获取 | 约定目录 + 清晰报错；不做下载器 | MVP 用户自带 MAA 官方包 |
| D12 | MVP 边界 | 四件套 + Copilot；Win32 连接不进首批 | 见 [002](002-mvp.md) |
| D13 | C++ 基建 | 全 vcpkg（spdlog、doctest）；不链 MaaUtils | 与 MAA 构建生态解耦；重复成本可控 |
| D14 | 更新分发 | MVP 完全不做 | 防范围蠕变，写死边界 |
| D15 | 安全模型 | 默认绑定 `127.0.0.1`；非回环绑定须配置 token。`/api` 与 `/ws` 按请求来源鉴权，回环来源免验，静态页面开放。**仅 Debug 构建**（未定义 `NDEBUG`）支持环境变量 `MAAWEB_DEBUG_NO_AUTH=1` 临时跳过 `/api` 与 `/ws` 的 token 校验（构造 `HttpServer` 时快照并打启动告警）；Release/RelWithDebInfo/MinSizeRel 编译后恒不生效 | 允许本机直接访问和远程打开 token 输入页；调试期免凭据冒烟，但不把后门带入发布构建 |
| D16 | 测试 | doctest；只测 Adapter 契约 + 配置 + 队列逻辑 | 最小骨架，不为覆盖率立 KPI |
| D17 | 文档语言 | 中文（命令/路径/术语英文） | 与 MAA 主仓库一致 |
| D18 | 前端 UI 基建 | Tailwind CSS 4 + shadcn-svelte（nova 风格、bits-ui 底座、lucide 图标）+ sv-router 文件路由；不引入 SvelteKit | 组件源码按需拷入仓库、无运行时库锁定；保持纯 Vite SPA，与 D4 无 SSR 一致 |
| D19 | 前端资源发布形态（2026-12-22 嵌入轮） | 发布构建 `MAAWEB_EMBED_FRONT=ON` 经 CMakeRC（vcpkg `cmakerc`，OBJECT 库 PRIVATE 链入）把 `front/dist` 编入 `libMaaWebUI`；运行时来源解析序 `MAAWEB_FRONT_DIR`（env 逃生口，指向不存在即拒启）> 嵌入 > 目录搜索链（仅未嵌入构建可达）；缓存头 `assets/*` immutable、其余 no-cache；静态路径未命中时，仅无扩展名的路径回退到 `index.html` | 单二进制分发无需旁置静态目录；httplib mount 只认文件系统 → 嵌入模式以 catch-all 处理器直读内存 FS；默认 OFF，开发流目录搜索链不变 |
| D20 | M2 Core 集成落地（2026-12-22 Native 轮） | Native 永不 `dlclose`（析构只 `AsstStop` + `AsstDestroy`）；`--core-dir` 显式独占候选链、探测/装载失败拒启，自动探测命中后失败警告降级 Stub；`AsstSetConnectionExtras` 经 `POST /api/connect` 的 `extras` 对象透传（C1 起已知模拟器按配置名传递，MaaFw 等按 `touch_mode`，详见 [001](001-architecture.md) 连接参数，适配器层校验对象），为连接附加配置唯一通道；Native 契约测试由 `MAAWEB_TEST_CORE_DIR` 门控安全子集 | core 全局静态状态 teardown 不可控（GUI 先例均永不卸载）；显式意图不静默回落；C API 对非对象行为未定义；防漂移用 Stub 全量 + Native 门控子集 + 手动冒烟 |
| D21 | 前端 i18n（2026-12-22） | 手写 `front/src/lib/i18n/`（模块级 `$state` locale + 类型化扁平键字典，不引运行时库）；文案按需从 MaaWpfGui `Res/Localizations` 抽取，概念一致时复用 WPF 键名与译文（AGPL-3.0 归属随键保留），Web 专属用 `Web.*`；首发 `zh-cn`（基准）+ `en-us`，`en-us` 缺键回退 `zh-cn`；语言偏好存 `localStorage["maaweb.locale"]`（按浏览器/设备各自保存），初始按浏览器语言探测；daemon 错误体 code 化并入 M3（已落地：`Web.Error.*` + `lib/api/error-message.ts`） | 纯 Vite SPA + Svelte 5 无需重型 i18n 库；M3 大面积 UI 前先立键规范与 WPF 对齐，避免返工；不整包导入 2700+ 键（多数属于非目标功能且带桌面假设）；localStorage 与主题偏好一致且冷开不闪 |
| D22 | WebView 依赖（2026-12-24） | 仓库内 vcpkg overlay port（`overlay-ports/zserge-webview`）覆写默认 registry 端口，pin 上游 `webview/webview` master commit `f244320`（`version-string` `0.12.0-58-gf244320`），只构建静态库并导出 `webview::core_static` 与 `find_package(webview CONFIG)`；Windows WebView2 头文件依赖 vcpkg `webview2-sdk`，补丁禁用上游 configure 期 FetchContent；升级须显式改 REF 与版本串 | 默认 `zserge-webview` 0.12.0 端口仅拷贝单头并字符串改宏、无 CMake target/config 且落后 master 58 提交；overlay 保留“依赖只走 vcpkg”（规则 6）且仓库内可复现，不改全局 `~/vcpkg`；静态链接维持单二进制分发 |
| D23 | 出站 HTTP（2026-12-30） | C++ 生产代码统一经 `webui/net` 的 `HttpTransport` / `CurlHttpClient` 发送，libcurl 由 vcpkg 提供；含壳的 daemon 探测与停机。cpp-httplib 继续用于入站服务与测试。后续资源拉取沿用此决策（[014](archive/014-resource-data-api.md)、[015](archive/015-outbound-http-queue.md)） | 集中处理 TLS、代理、超时、取消、响应大小和日志脱敏；重试、目标回退及业务策略由上层决定 |
| D24 | SDL3 桌面平台能力层（2026-12-30） | 允许引入 SDL3 作为 `desktop` 私有平台能力实现，首期仅承担系统托盘；经 vcpkg 引入并显式 pin 稳定版 `3.4.22`（`default-features: false`，Linux 仅保留 `dbus` feature）。主窗口仍由 zserge-webview 自建（`webview_create` 的 `window` 恒为 `nullptr`），禁止把 SDL 窗口作为 WebView 宿主。托盘主线程创建/销毁，不开 `SDL_INIT_VIDEO`，用主线程周期 `SDL_PumpEvents()` 与 `webview_run` 共存（Windows 初始化前设 `SDL_HINT_WINDOWS_ENABLE_MESSAGELOOP=0`）。**不使用** SDL 3.6 预览接口（`SDL_notification.h`、`SDL_CreateTrayWithProperties`、鼠标穿透 API）；系统通知留 provider 接口，Overlay 按 [003](003-backlog.md) P2 独立轻页面方案，若改 SDL 原生自绘 HUD 须重开本条与 D6/D18 | 仓库 baseline 与最新正式版均为 `3.4.22`，`SDL_notification` 等标注 `since 3.6.0` 的 API 仅存在于 `preview-3.5.x` 开发分支（当前 vcpkg master 也是 preview tag），不依赖未定型 API。Linux `webview_create` 外部窗口参数要求 `GtkWindow*`，SDL 只给得出 X11 XID / Wayland `wl_surface*`，强行传入必崩；Win32/macOS 非 owned 嵌入又不接管父窗口尺寸与关闭链，且引发双事件泵与 airspace 问题。SDL 只做托盘可在复用单窗口与 `OwnedDaemon` 生命周期的前提下收敛 win32/gtk/mac 三份托盘代码；限制是 Linux 由 SDL 通过 GTK3 动态加载 Ayatana AppIndicator 或 AppIndicator（GNOME 需扩展，纯 D-Bus 实现晚于 3.4.22，见 [024](archive/024-sdl3-tray.md)）且 `3.4.22` 左键统一弹菜单（无单独 activate 回调） |
| D25 | Windows x64 增量包 | `windows-release` 使用 `x64-windows-static-md` 静态链接第三方库，保留动态 MSVC CRT 和 D3 的两个共享库。安装和 ZIP 均在根目录仅放 `MaaWeb.exe`、`MaaWebUI.dll`、`MaaWebDesktop.dll`，复用原版核心和资源 | MAA v6.23.5 的 `Bootstrapper.UnknownDllDetected` 会拒绝根目录中未列入白名单且文件名不含 maa 的 DLL。该布局允许原版与 MaaWeb 各自启动，并沿用 D11、D19 |
| D26 | Linux x86_64 增量包 | `linux-release` 使用 `x64-linux`，安装和 tar.gz 均平铺 `MaaWeb`、`libMaaWebUI.so`、`libMaaWebDesktop.so`。入口通过 `$ORIGIN` 查找同目录共享库 | 直接覆盖到官方 Linux x86_64 解压目录，保留 `maa` 并复用原版核心和资源。沿用 D3、D11、D19，桌面运行库由系统提供 |
| D27 | 统一日程内核（2027-01-02） | 只做**薄内核**：游戏历与墙钟、per-entry 决策协议（整条跳过 / 变体选择 / 参数门控）、执行记录、只读预览；**不含定时触发器**（留 [011](011-taskqueue-parity.md) P3.2）。计划见 [027](027-schedule-kernel.md)。**推翻** [023](023-resource-data-api-parity.md) 的「daemon 不实现 `-1` 时间轮换、由前端解析」 | 触发器需长驻线程、错过补偿、运行态互斥与强制启动；门控是启动时一次纯函数，硬合成一个调度器会让纯函数部分被线程与锁污染 |
| D27a | 日程时间基准 | 游戏历（客户端固定时区偏移 + 每日 04:00 换日）用于周排班 / 每日 / 每月 / 关卡开放；**daemon 本机墙钟仅用于 Infrast 自定义方案时段**；活动窗口是数据（epoch ms） | 对齐上游 `ToYjDateTime()` 与 `DateTime.Now.ToLocalTime()`；同一任务内两套时间基是有意为之 |
| D27b | 执行记录 | 存游戏历键（`yj_day` / `yj_month` / `iso_week`）+ `client_type` + `at_ms`；**daemon 独占写**，`PUT /api/tasks` / `PUT /api/config` 中的 `records` 一律被 daemon 现有值覆盖；复制任务 / 导入配置清空 | 避免整份 PUT 覆盖刚写回的记录；避免切客户端后误跳过。上游 Mall 无 `ClearTaskData`（复制继承「今天已完成」），此处为有意差异 |
| D27c | Infrast 方案时段跨午夜 | **不支持**，`start > end` 在导入与写入校验时报错 | 与上游 `p[0] <= now <= p[1]` 一致，避免静默错配 |
| D27d | 日程字段与配置 `version` | **不 bump**：全部为可选字段，且 `gui` 未知键透传、旧 daemon 会忽略 | 保持向前兼容 |
| D27e | 预览与启动一致性 | 预览与启动**共用同一 evaluate 函数**；全部跳过仍返回 `409 no_runnable_tasks` | 避免「预览能跑、启动跳过」；不改变现有启动语义 |
| D27f | 不照搬上游惰性星期 | 每次评估实时计算游戏历，不缓存 `CurDayOfWeek` | 上游 `CurDayOfWeek` 只在鹰历 00:00/12:00 整点或跨日刷新，04:00 刚过的启动可能用前一天星期 |

## 修改规程

推翻任一决策：先改本表 + 对应架构文档，再动代码。禁止只改代码不改文档。
