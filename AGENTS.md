# AGENTS.md

本文件是 MaaWeb 仓库的 AI agent / 协作者操作手册。改代码前先读完本文；架构分歧以 `docs/plan/001-architecture.md` 为准。

当前进度：M0–M3 已完成，剩余 Native 真机验证见 [MVP 里程碑](docs/plan/002-mvp.md)。M4 已实现 entry 双模式、WebView 窗口、DevTools 与 `/api/shutdown`；已接入 Windows/Linux 托盘、关窗常驻和 Copilot 单作业流程，平台验收见 [024](docs/plan/archive/024-sdl3-tray.md)。

## 项目是什么

MaaWeb 是 MAA（明日方舟小助手）的 C++ + Web 跨平台前端，当前处于 MVP 推进阶段。

差异化定位（相对 MaaWpfGui / MAAUnified / MaaMacGui）：

1. **Web 原生**：webui 是独立 HTTP/WebSocket 服务，浏览器与 desktop 壳同等访问，远程访问（局域网手机控制电脑 MAA）是明确目标而非附加物。
2. **与 MaaCore 零胶水**：同为 C++，直接消费 `Asst*` C API，无跨语言绑定层。
3. **体积轻**：系统 WebView（zserge-webview），无 Chromium 捆绑，无 .NET/ Avalonia 运行时。

## 项目不是什么（非目标）

- 不追求与 MaaWpfGui 全功能对齐（Overlay、外部通知、防睡眠、远程控制轮询等见 `docs/plan/003-backlog.md`）。
- 不做 SSR / 服务端渲染 HTML。C++ 只产出 JSON API 与静态文件，页面由前端全权渲染。
- MVP 不做任何更新器（MirrorChyan 资源更新列 P1，自更新列 P2）。
- 不进入 MAA 构建生态：不链接 MaaUtils、不把 MaaCore 源码纳入本仓库依赖树。

## 模块与职责边界

| 模块 | 职责 | 禁止 |
| --- | --- | --- |
| `webui/` | daemon 本体（SHARED 库）：静态文件 + REST/WS API、经 `MaaCoreAdapter` 调度 MaaCore、配置管理、事件总线；所有头文件放 `include/` 并与 `src/` 分层镜像；`app/` 只留组合根/生命周期，REST 适配在 `http/http_api_*`，队列共享操作在 `tasks/queue_control`；doctest 在 `webui/tests/` | 渲染 HTML；直接散落调用 MaaCore 导出函数；在 `src/` 下新建头文件 |
| `common/` | 进程早期可用的叶子模块 `MaaWebCrash`：固定缓冲崩溃日志格式化与平台崩溃处理器，entry 和 webui 共用 | 依赖 webui/desktop/entry、spdlog 或业务模块；在崩溃处理器内加锁或分配内存 |
| `desktop/` | 壳：`run_shell` 创建 zserge-webview 窗口，管理 SDL3 托盘与窗口显隐，支持 `MAAWEB_DEVTOOLS=1` | 直接接触 MaaCore；实现业务逻辑（一律走 webui 的 HTTP/WS） |
| `entry/` | `MaaWeb` 入口：解析 CLI，默认复用或启动后台 daemon 后开窗；`--no-gui` 在本进程运行 daemon | 任何业务逻辑 |
| `front/` | Svelte 5 + Vite + TypeScript，全部页面渲染；`src/lib/api/` 为 daemon 客户端单例，`src/lib/i18n/` 为手写 i18n（`zh-cn` 基准 + `en-us`，复用 WPF 键名/译文，D21），`src/routes/` 为文件路由 | 依赖任何 C++ 侧模板产物；界面硬编码文案（新增文案一律进 `lib/i18n/locales/`） |

## 硬性架构规则

1. **进程拓扑（D3）**：`MaaWeb` 同时链接 `MaaWebUI` 和 `MaaWebDesktop`，`--no-gui` 不开窗，仍需桌面库及其链接依赖。daemon 独占 MaaCore 句柄、任务队列、配置和事件总线。壳与浏览器仅通过 HTTP/WS 访问业务，禁止直接调用业务函数。壳将通配监听地址映射到回环，显式非回环 host 按原地址携 token 连接。壳先探测已有 daemon，正常退出时仅通知本次自启的 daemon 停机。
2. **MaaCore 集成**：只通过 `webui/include/core/maa_core_adapter.h` 的 `MaaCoreAdapter` 接口访问（`CoreNative` / `CoreStub`）；Native 运行时 `dlopen`/`LoadLibrary` 加载，禁止构建期链接，**不 dlclose**（D20：析构 `AsstStop` + `AsstDestroy`，句柄随进程退出）。必须保留 `CoreStub`（无 core 开发模式，`--skip-core` 或自动探测失败降级）。vendored `AsstCaller.h`/`AsstPort.h` 在 `webui/include/core/asst/`（AGPL-3.0，仓库整体许可证待定，见[后续需求](docs/plan/003-backlog.md)）；`AsstMsg` 与 `InstanceOptionKey` 数值常量在 `core/asst_msg.h` / `maa_core_adapter.h` 自带副本。
3. **回调线程边界**：`AsstApiCallback` 在 MaaCore 内部线程触发，回调内唯一允许的动作是把 `(msg, details_json)` 经 `EventBus::publish_raw` 投递（拷贝 + 无锁入队），禁止在回调内解析 JSON、阻塞、锁链、HTTP 写或做 UI 假设。
4. **无 SSR**：C++ 不产出 HTML。任何"在服务端拼页面"的提议都违背既定决策，如需重开议题先改 `docs/plan/000-overview.md` 的决策记录。
5. **安全模型（D15）**：默认绑定 `127.0.0.1`，按**请求来源**回环免 token；监听非回环地址时强制 token，首次启动生成并写入配置。`set_pre_routing_handler` 单点校验 `/api` 与 `/ws` 升级，接受 `Authorization: Bearer <token>` 或 `?token=`（等价）；静态 SPA 壳**故意放开**（远程无凭据冷开由前端门页引导），不是漏洞。非回环监听且 token 为空时拒绝启动。Debug 构建（未定义 `NDEBUG`）另有开发逃生口：`MAAWEB_DEBUG_NO_AUTH=1` 在 `HttpServer` 构造时快照并跳过 `/api` 与 `/ws` 的 token 校验（启动日志告警）；Release/RelWithDebInfo/MinSizeRel 编译后恒不生效，不改变 token 生成与配置行为。
6. **依赖管理**：C++ 依赖只走 vcpkg（`vcpkg.json`），前端只走 pnpm（`front/package.json`）。禁止 FetchContent / 子模块引入第三方库，除非决策记录更新。
7. **资源与 core 获取**：MVP 采用约定目录 + 清晰报错。查找顺序 `--core-dir` > `MAA_CORE_DIR` > 可执行文件同目录；目录需含 `MaaCore.dll` / `libMaaCore.so`（macOS `libMaaCore.dylib`）与 `resource/`。`--core-dir` 显式给出时独占候选链，探测或装载失败拒启；自动探测命中但装载失败警告降级 Stub；`--skip-core` 显式 Stub；降级事实经 `GET /api/status` 的 `core_mode` 上报。注意 `AsstLoadResource` 接收 resource 的**上级目录**（即 core 所在目录）。数据根目录 = 可执行文件同目录：默认配置 `config/maaweb.json`（`--config` 覆盖）、主日志 `logs/maaweb.log`、事件日志 `debug/events.log`、core 侧 `cache/` 与 `debug/asst.log`。
8. **配置读写**：三层优先级 CLI > `maaweb.json` > 内置默认；`GET /api/config` 原文返回、`PUT /api/config` 整份替换 + 严格校验，未知字段透传；`version` 不识别拒启，损坏优先 `.bak` 恢复、双坏拒启；写盘原子替换 + POSIX 0600。

## 构建与运行

```bash
# C++ 开发构建（需要 VCPKG_ROOT 环境变量，Ninja 生成器）
cmake --preset vcpkg
cmake --build build
ctest --test-dir build

# 可选，启用真实 core 契约与资源测试（未设或为空时跳过整个 Native 组）
MAAWEB_TEST_CORE_DIR=/path/to/core ctest --test-dir build

# 无显示环境运行 daemon 必须加 --no-gui；默认模式会尝试打开 WebView
./build/entry/MaaWeb --no-gui --skip-core               # Stub 模式
./build/entry/MaaWeb --no-gui --core-dir /path/to/core  # 指定真实 core（失败拒启）

# 发布构建（前端资源嵌入，产物在 build-embed/）
cd front && pnpm build && cd ..
cmake --preset vcpkg-embed
cmake --build build-embed

# Windows x64 增量包（先构建 front/dist，在 VS x64 开发环境中执行，见 D25）
cmake --preset windows-release
cmake --build build-windows-release
cmake --install build-windows-release
cmake --build build-windows-release --target package

# Linux x86_64 增量包（先构建 front/dist，需 GTK 3、WebKitGTK 4.1 开发文件，见 D26）
cmake --preset linux-release
cmake --build build-linux-release
cmake --install build-linux-release
cmake --build build-linux-release --target package

# 前端
cd front
pnpm install
pnpm dev      # 开发：Vite 代理 /api、/ws 到 daemon（默认 127.0.0.1:9527）
pnpm build    # 产物输出 front/dist，供 webui 挂载/嵌入
pnpm check    # svelte-check + tsc
```

代码风格：C++ 使用 `.clang-format`（C++20）；前端遵循现有 Svelte/TS 约定，不做服务端格式化。

Skill：前端涉及 shadcn-svelte 组件（新增/更新/定制/组合）时，加载 `shadcn-svelte` skill——`front/components.json` 的存在即为其触发条件，它提供项目上下文、组件文档与用法示例。

## 测试约定

- C++ 使用 **doctest**（vcpkg），测试源文件与 CTest 分组见 [webui/tests/CMakeLists.txt](webui/tests/CMakeLists.txt)。
- `maaweb-tests` 排除 `native` 套件，`maaweb-native-tests` 单独运行该套件。Native 组验证 Adapter 安全子集和下列真实资源，无需连接设备，不启动游戏任务。
  - 公招 Tag 词典读取 `resource/recruitment.json`，有英文服资源时也检查译名。
  - 干员目录读取 `resource/battle_data.json`，有阿米娅头像时也检查头像读取。
  - 物品目录读取 `resource/item_index.json`，检查固源岩及其图标 `resource/template/items/30012.png`。
  - 基建方案枚举 `resource/custom_infrast/` 中的内置预设，验证自定义基建任务追加、改参与越界拒绝。
- `MAAWEB_TEST_CORE_DIR` 应指向与平台匹配的 MaaCore 发布目录，包含动态库、运行依赖和完整的 `resource/`。未设置或为空时，`maaweb-tests --native` 返回 77，CTest 将 Native 组标为 `Skipped`。报告验证结果时须单列该组是否实际运行。
- HTTP/WS handler 靠 curl / wscat 冒烟，不为覆盖率立 KPI。
- 前端 MVP 不立测试。

## 参考源码

以下上游路径相对于 MaaAssistantArknights 仓库根目录（本地示例：`~/Repo/MaaAssistantArknights`）：

- `include/AsstCaller.h` —— MaaCore 的 C API 全集（本项目的接口事实来源；本仓库 vendored 副本在 `webui/include/core/asst/`，上游演进时重新拷贝同步）。
- `src/MaaWpfGui/Main/AsstProxy.cs` —— 回调分发、连接、任务编排的"正统"参考实现。
- MAAUnified（独立仓库 `github.com/MaaAssistantArknights/MAAUnified`；主仓 #19684 已移除子模块）的 `CoreBridge/` —— 异步抽象 + Stub 分离的先例；`Platform/` —— 托盘/通知/热键的 per-platform 降级链先例。
- 配置格式参考：`src/MaaWpfGui/Configuration/`（`gui.new.json` schema）。

## 计划与决策

- [现行计划](docs/plan/)：`000-overview.md` 记录决策，`001-architecture.md` 定义架构与 API，`002-mvp.md` 跟踪里程碑，`003-backlog.md` 列出后续需求与非目标。历史记录见 [archive/](docs/plan/archive/)。
- 任何推翻既有决策的改动，必须同步更新对应决策记录，不许只改代码。
