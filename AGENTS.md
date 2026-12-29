# AGENTS.md

本文件是 MaaWeb 仓库的 AI agent / 协作者操作手册。改代码前先读完本文；架构分歧以 `docs/plan/001-architecture.md` 为准。

当前进度：MVP M0 / M1 / M1.5 / M2 已完成（见 `docs/plan/002-mvp.md`），当前进行 M3（任务队列与执行）。M4 desktop 壳尚未装配：`entry/` 目前两种模式都直接运行 daemon，`desktop/src/shell.cpp` 为占位。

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
| `desktop/` | 壳：zserge-webview 窗口、托盘、通知等 per-platform 桌面集成（M4 规划，当前占位） | 直接接触 MaaCore；实现业务逻辑（一律走 webui 的 HTTP/WS） |
| `entry/` | 唯一二进制 `MaaWeb` 的入口：解析 CLI 参数、两套装配栈调度（目标形态：默认 spawn 后台 daemon + webview 壳；`--no-gui` 直接作 daemon；M4 前均直接运行 daemon）、生命周期联动 | 任何业务逻辑 |
| `front/` | Svelte 5 + Vite + TypeScript，全部页面渲染；`src/lib/api/` 为 daemon 客户端单例，`src/lib/i18n/` 为手写 i18n（`zh-cn` 基准 + `en-us`，复用 WPF 键名/译文，D21），`src/routes/` 为文件路由 | 依赖任何 C++ 侧模板产物；界面硬编码文案（新增文案一律进 `lib/i18n/locales/`） |

## 硬性架构规则

1. **进程拓扑（D3 二次修订，M4 落地）**：单二进制 `MaaWeb`，两套装配栈——双击默认 → entry 壳进程后台 spawn `MaaWeb --no-gui` daemon 子进程（re-exec 自身）后装配 `MaaWebDesktop` 库开窗；`--no-gui` → 本进程装配 `MaaWebUI` 库即 daemon。daemon 进程是唯一业务持有者（MaaCore 句柄、任务队列、配置、事件总线）；壳与浏览器是同一 API 的两个客户端。壳与 daemon 之间只允许 loopback HTTP/WS 通信，禁止直接函数调用式的业务耦合。壳启动先探测存活 daemon 去重；托盘/壳退出通知 daemon 优雅停机。
2. **MaaCore 集成**：只通过 `webui/include/core/maa_core_adapter.h` 的 `MaaCoreAdapter` 接口访问（`CoreNative` / `CoreStub`）；Native 运行时 `dlopen`/`LoadLibrary` 加载，禁止构建期链接，**不 dlclose**（D20：析构 `AsstStop` + `AsstDestroy`，句柄随进程退出）。必须保留 `CoreStub`（无 core 开发模式，`--skip-core` 或自动探测失败降级）。vendored `AsstCaller.h`/`AsstPort.h` 在 `webui/include/core/asst/`（AGPL-3.0，仓库整体许可证待定，见 003）；`AsstMsg` 与 `InstanceOptionKey` 数值常量在 `core/asst_msg.h` / `maa_core_adapter.h` 自带副本。
3. **回调线程边界**：`AsstApiCallback` 在 MaaCore 内部线程触发，回调内唯一允许的动作是把 `(msg, details_json)` 经 `EventBus::publish_raw` 投递（拷贝 + 无锁入队），禁止在回调内解析 JSON、阻塞、锁链、HTTP 写或做 UI 假设。
4. **无 SSR**：C++ 不产出 HTML。任何"在服务端拼页面"的提议都违背既定决策，如需重开议题先改 `docs/plan/000-overview.md` 的决策记录。
5. **安全模型（D15）**：默认绑定 `127.0.0.1`，按**请求来源**回环免 token；监听非回环地址时强制 token，首次启动生成并写入配置。`set_pre_routing_handler` 单点校验 `/api` 与 `/ws` 升级，接受 `Authorization: Bearer <token>` 或 `?token=`（等价）；静态 SPA 壳**故意放开**（远程无凭据冷开由前端门页引导），不是漏洞。非回环监听且 token 为空时拒绝启动。
6. **依赖管理**：C++ 依赖只走 vcpkg（`vcpkg.json`），前端只走 pnpm（`front/package.json`）。禁止 FetchContent / 子模块引入第三方库，除非决策记录更新。
7. **资源与 core 获取**：MVP 采用约定目录 + 清晰报错。查找顺序 `--core-dir` > `MAA_CORE_DIR` > 可执行文件同目录；目录需含 `MaaCore.dll` / `libMaaCore.so`（macOS `libMaaCore.dylib`）与 `resource/`。`--core-dir` 显式给出时独占候选链，探测或装载失败拒启；自动探测命中但装载失败警告降级 Stub；`--skip-core` 显式 Stub；降级事实经 `GET /api/status` 的 `core_mode` 上报。注意 `AsstLoadResource` 接收 resource 的**上级目录**（即 core 所在目录）。数据根目录 = 可执行文件同目录：默认配置 `config/maaweb.json`（`--config` 覆盖）、主日志 `logs/maaweb.log`、事件日志 `debug/events.log`、core 侧 `cache/` 与 `debug/asst.log`。
8. **配置读写**：三层优先级 CLI > `maaweb.json` > 内置默认；`GET /api/config` 原文返回、`PUT /api/config` 整份替换 + 严格校验，未知字段透传；`version` 不识别拒启，损坏优先 `.bak` 恢复、双坏拒启；写盘原子替换 + POSIX 0600。

## 构建与运行

```bash
# C++ 开发构建（需要 VCPKG_ROOT 环境变量，Ninja 生成器）
cmake --preset vcpkg
cmake --build build
ctest --test-dir build

# 可选：真实 core 的 Native 契约测试子集（未设则跳过该用例）
MAAWEB_TEST_CORE_DIR=/path/to/core ctest --test-dir build

# 运行 daemon（M4 前 --no-gui 与默认行为相同，均直接运行 daemon）
./build/MaaWeb --no-gui --skip-core          # Stub 模式
./build/MaaWeb --no-gui --core-dir <dir>     # 指定真实 core（失败拒启）

# 发布构建（前端资源嵌入，产物在 build-embed/）
cd front && pnpm build && cd ..
cmake --preset vcpkg-embed
cmake --build build-embed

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

- C++ 侧测试框架：**doctest**（vcpkg）。现有用例：`test_config.cpp`（配置读写/恢复/优先级）、`test_event_bus.cpp`（事件归一化/落盘/停机）、`test_core_adapter.cpp`（Adapter 契约，Stub 全量 + Native 门控安全子集）。M3 任务队列纯逻辑测试在接入 `tasks/` 时补入 `webui/tests/`。
- Native 子集由 `MAAWEB_TEST_CORE_DIR` 门控（指向含 core 动态库与 `resource/` 的目录）；默认 ctest 不依赖真实 core。
- HTTP/WS handler 靠 curl / wscat 冒烟，不为覆盖率立 KPI。
- 前端 MVP 不立测试。

## 参考源码

调研 MAA 行为时参考 `~/Repo/MaaAssistantArknights/src`：

- `include/AsstCaller.h` —— MaaCore 的 C API 全集（本项目的接口事实来源；本仓库 vendored 副本在 `webui/include/core/asst/`，上游演进时重新拷贝同步）。
- `src/MaaWpfGui/Main/AsstProxy.cs` —— 回调分发、连接、任务编排的"正统"参考实现。
- MAAUnified（独立仓库 `github.com/MaaAssistantArknights/MAAUnified`；主仓 #19684 已移除子模块）的 `CoreBridge/` —— 异步抽象 + Stub 分离的先例；`Platform/` —— 托盘/通知/热键的 per-platform 降级链先例。
- 配置格式参考：`src/MaaWpfGui/Configuration/`（`gui.new.json` schema）。

## 计划与决策

- 现行计划：`docs/plan/000-overview.md`（定位与决策记录）、`001-architecture.md`（架构与 API）、`002-mvp.md`（里程碑与完成状态）、`003-backlog.md`（P1/P2 与非目标）、`004-connection-settings.md`（连接设置页对齐 MaaWpfGui 的 C1–C4 计划）、`005-m3-frontend.md` 总览 + `010-m3-frontend-wrapup.md`（M3 前端剩余 native 冒烟收尾）；已完成的 M3 前端步骤文档 `006–009` 已归档至 `docs/plan/archive/`。
- 任何推翻既有决策的改动，必须同步更新对应决策记录，不许只改代码。
