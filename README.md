# MaaWeb

MAA（明日方舟小助手）的 C++ + Web 跨平台前端，当前处于立项验证阶段。

## 定位

相对 MaaWpfGui / MAAUnified / MaaMacGui 的差异化：

- **Web 原生**：webui 是独立 HTTP/WebSocket 服务，浏览器与 desktop 壳同等访问；远程访问（局域网手机控制电脑 MAA）是明确目标而非附加物。
- **与 MaaCore 零胶水**：同为 C++，直接消费 `Asst*` C API（运行时 `dlopen`/`LoadLibrary` 加载，无跨语言绑定层）。
- **体积轻**：系统 WebView（zserge-webview），无 Chromium 捆绑、无 .NET/Avalonia 运行时。

单二进制 `MaaWeb`，两套装配栈：双击默认为壳进程（后台 spawn `MaaWeb --no-gui` daemon 后开窗）；`MaaWeb --no-gui` 则本进程即 daemon。daemon 是唯一业务持有者，壳与浏览器走同一套 loopback HTTP/WS API。

## 构建

C++（需要 `VCPKG_ROOT` 环境变量，Ninja 生成器）：

```bash
cmake --preset vcpkg     # 或 cmake --preset default（CMakeUserPresets 指定本地 VCPKG_ROOT）
cmake --build build
ctest --test-dir build
```

前端（pnpm）：

```bash
cd front
pnpm install
pnpm dev     # 开发：Vite dev server，/api 与 /ws 代理到 webui daemon
pnpm build  # 产物输出到 front/dist，供 webui 静态挂载
```

## 发布构建（前端资源嵌入）

先 `pnpm build` 产出 `front/dist`，再开启嵌入选项配置（产物目录 `build-embed`）：

```bash
cd front && pnpm build && cd ..
cmake --preset vcpkg-embed   # = vcpkg + MAAWEB_EMBED_FRONT=ON
cmake --build build-embed
```

`front/dist` 缺失或残缺（无 `index.html`）时 configure 直接报错。嵌入构建的页面由 `libMaaWebUI` 内存 FS 直接服务，无需旁置静态目录；`MAAWEB_FRONT_DIR` 环境变量可强制指回文件系统目录（指向不存在即拒启），用于不重编 C++ 替换前端调试。

## core 装载

daemon 启动时按以下顺序查找 MaaCore：

1. `--core-dir <dir>` 启动参数（显式指定时**独占**：该目录探测或装载失败将拒绝启动，不做静默回落）
2. `MAA_CORE_DIR` 环境变量指定的目录
3. 可执行文件同目录

目录内应含 `MaaCore.dll` / `libMaaCore.so` 与 `resource/` 子目录。注意 `AsstLoadResource` 接收的是 resource 的**上级目录**。任一环节失败将给出结构化报错（缺哪个路径、怎么修）；自动探测命中但装载失败时降级 Stub 并警告（`GET /api/status` 的 `core_mode` 如实上报 `native` / `stub`）。无 core 环境可用 `--skip-core` 以 Stub 驱动开发与测试。

## 计划

现行计划与决策记录见 `docs/plan/`（定位与决策、架构与 API、MVP 里程碑、P1/P2 与非目标）。
