# AGENTS.md

本文件是 MaaWeb 仓库的 AI agent / 协作者操作手册。改代码前先读完本文；架构分歧以 `docs/plan/001-architecture.md` 为准。

## 项目是什么

MaaWeb 是 MAA（明日方舟小助手）的 C++ + Web 跨平台前端，处于立项验证阶段。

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
| `webui/` | daemon 本体（SHARED 库）：静态文件 + REST/WS API、经 `MaaCoreAdapter` 调度 MaaCore、配置管理、事件总线 | 渲染 HTML；直接散落调用 MaaCore 导出函数 |
| `desktop/` | 壳：zserge-webview 窗口、托盘、通知等 per-platform 桌面集成 | 直接接触 MaaCore；实现业务逻辑（一律走 webui 的 HTTP/WS） |
| `entry/` | 唯一二进制 `MaaWeb` 的入口：解析参数、两套装配栈调度（默认 spawn 后台 daemon + webview 壳；`--no-gui` 直接作 daemon）、生命周期联动 | 任何业务逻辑 |
| `front/` | Svelte 5 + Vite + TypeScript，全部页面渲染 | 依赖任何 C++ 侧模板产物 |

## 硬性架构规则

1. **进程拓扑（D3 二次修订）**：单二进制 `MaaWeb`，两套装配栈——双击默认 → entry 壳进程后台 spawn `MaaWeb --no-gui` daemon 子进程（re-exec 自身）后装配 `MaaWebDesktop` 库开窗；`--no-gui` → 本进程装配 `MaaWebUI` 库即 daemon。daemon 进程是唯一业务持有者（MaaCore 句柄、任务队列、配置、事件总线）；壳与浏览器是同一 API 的两个客户端。壳与 daemon 之间只允许 loopback HTTP/WS 通信，禁止直接函数调用式的业务耦合。壳启动先探测存活 daemon 去重；托盘/壳退出通知 daemon 优雅停机。
2. **MaaCore 集成**：只通过 `MaaCoreAdapter` 接口访问；运行时 `dlopen`/`LoadLibrary` 加载 `MaaCore` 动态库，禁止构建期链接。必须保留 `MaaCoreStub`（UI 预览/无 core 开发模式，参考 MaaWpfGui 的 `--skip-core-init`）。
3. **回调线程边界**：`AsstApiCallback` 在 MaaCore 内部线程触发，回调内只允许把 `(msg, details_json)` 投递进事件总线，禁止在回调内做任何阻塞操作、锁链、HTTP 写、直接 UI 假设。
4. **无 SSR**：C++ 不产出 HTML。任何"在服务端拼页面"的提议都违背既定决策，如需重开议题先改 `docs/plan/000-overview.md` 的决策记录。
5. **安全模型**：默认绑定 `127.0.0.1` 免 token；监听非回环地址时强制 token（`set_pre_routing_handler` 校验 `Authorization`），token 首次启动生成并写入配置。所有 API 与 WS 升级都要过这一关。
6. **依赖管理**：C++ 依赖只走 vcpkg（`vcpkg.json`），前端只走 pnpm（`front/package.json`）。禁止 FetchContent / 子模块引入第三方库，除非决策记录更新。
7. **资源与 core 获取**：MVP 采用约定目录 + 清晰报错（`MAA_CORE_DIR` 环境变量或可执行文件同目录查找 `MaaCore.dll` / `libMaaCore.so` 与 `resource/` 目录；注意 `AsstLoadResource` 接收 resource 的**上级目录**）。

## 构建与运行

```bash
# C++（需要 VCPKG_ROOT 环境变量，Ninja 生成器）
cmake --preset vcpkg
cmake --build build

# 运行测试
ctest --test-dir build

# 前端
cd front
pnpm install
pnpm dev      # 开发（配合 webui 的静态服务或 Vite 代理）
pnpm build    # 产物输出供 webui 挂载
```

代码风格：C++ 使用 `.clang-format`（C++20）；前端遵循现有 Svelte/TS 约定，不做服务端格式化。

Skill：前端涉及 shadcn-svelte 组件（新增/更新/定制/组合）时，加载 `shadcn-svelte` skill——`front/components.json` 的存在即为其触发条件，它提供项目上下文、组件文档与用法示例。

## 测试约定

- C++ 侧测试框架：**doctest**（vcpkg）。测试重点：`MaaCoreAdapter` 接口契约（Stub 驱动）、配置读写、任务队列纯逻辑。
- HTTP/WS handler 靠 curl / wscat 冒烟，不为覆盖率立 KPI。
- 前端 MVP 不立测试。

## 参考源码

调研 MAA 行为时参考 `~/Repo/MaaAssistantArknights/src`：

- `include/AsstCaller.h` —— MaaCore 的 C API 全集（本项目的接口事实来源）。
- `src/MaaWpfGui/Main/AsstProxy.cs` —— 回调分发、连接、任务编排的"正统"参考实现。
- MAAUnified（独立仓库 `github.com/MaaAssistantArknights/MAAUnified`；主仓 #19684 已移除子模块）的 `CoreBridge/` —— 异步抽象 + Stub 分离的先例；`Platform/` —— 托盘/通知/热键的 per-platform 降级链先例。
- 配置格式参考：`src/MaaWpfGui/Configuration/`（`gui.new.json` schema）。

## 计划与决策

- 现行计划：`docs/plan/000-overview.md`（定位与决策记录）、`001-architecture.md`（架构与 API）、`002-mvp.md`（里程碑）、`003-backlog.md`（P1/P2 与非目标）。
- 任何推翻既有决策的改动，必须同步更新对应决策记录，不许只改代码。
