# MaaWeb

MAA（明日方舟小助手）的 C++ + Web 跨平台前端。M0–M3 已完成，支持设备连接、任务编排与执行。M4 已实现桌面窗口、DevTools、双模式启动和 `/api/shutdown`，已接入 Windows/Linux 托盘、关窗常驻和 Copilot 单作业流程，平台验收见 [024](docs/plan/archive/024-sdl3-tray.md)。剩余真机验证见 [MVP 里程碑](docs/plan/002-mvp.md)。

## 定位

相对 MaaWpfGui / MAAUnified / MaaMacGui 的差异化：

- **Web 原生**：webui 是独立 HTTP/WebSocket 服务，浏览器与 desktop 壳同等访问；远程访问（局域网手机控制电脑 MAA）是明确目标而非附加物。
- **与 MaaCore 零胶水**：同为 C++，直接消费 `Asst*` C API（运行时 `dlopen`/`LoadLibrary` 加载，无跨语言绑定层）。
- **体积轻**：系统 WebView（zserge-webview），无 Chromium 捆绑、无 .NET/Avalonia 运行时。

`MaaWeb` 默认复用或启动后台 daemon 后开窗；`MaaWeb --no-gui` 在本进程运行 daemon。壳与浏览器通过同一套 HTTP/WS API 访问 daemon。当前可执行文件同时链接 `MaaWebUI` 和 `MaaWebDesktop`，无窗口运行仍需安装两库及其链接依赖（Linux 包括 WebKitGTK）。

## 构建

C++（需要 `VCPKG_ROOT` 环境变量，Ninja 生成器）：

```bash
cmake --preset vcpkg     # 或 cmake --preset default（CMakeUserPresets 指定本地 VCPKG_ROOT）
cmake --build build
ctest --test-dir build
```

Clang-Tidy 默认关闭。开发时可在配置阶段显式启用，检查 `webui`、`desktop`、`entry` 和 `webui/tests` 的项目源码：

```bash
cmake --preset vcpkg -DMAAWEB_ENABLE_CLANG_TIDY=ON
cmake --build build
```

规则位于根目录 `.clang-tidy`。检查结果只作为诊断输出，不会自动修复源码，也不会把告警升级为编译错误。配置过程会生成 `build/compile_commands.json`，供 IDE 和独立分析工具使用。

开发构建默认启用 `BUILD_TESTING`。配置时加 `-DBUILD_TESTING=OFF` 可跳过测试目标和 doctest 依赖。指定构建类型的预设为 `vcpkg-debug`（`build-debug`，`Debug`）和 `vcpkg-relwithdebinfo`（`build-relwithdebinfo`，`RelWithDebInfo`）。

前端（pnpm）：

```bash
cd front
pnpm install
pnpm dev     # 开发：Vite dev server，/api 与 /ws 代理到 webui daemon
pnpm build  # 产物输出到 front/dist，供 webui 静态挂载
pnpm check   # svelte-check + tsc
```

## 运行

默认（双击/无 `--no-gui`）为 desktop 壳模式：先探测目标端口上是否已有 MaaWeb daemon，有则直接开窗；没有则后台 spawn 自身 `MaaWeb --no-gui` 子进程，等端口就绪后装配 WebView 窗口：

```bash
./build/entry/MaaWeb --skip-core                    # 复用或启动后台 daemon 并开窗
MAAWEB_DEVTOOLS=1 ./build/entry/MaaWeb --skip-core  # 启用原生 DevTools
```

Windows 和 Linux 托盘可启动已保存的启用队列、停止任务或取消等待连接、隐藏和恢复窗口。关闭窗口默认退出。要让关窗后任务继续运行，在现有 `config/maaweb.json` 顶层的 `gui` 对象中设置 `"close_to_tray": true`，下次启动桌面壳生效。最小化行为不变。常驻时从托盘选择“退出”结束桌面壳。

Linux 需安装 `libayatana-appindicator3.so.1` 或 `libappindicator3.so.1`，GNOME 还需启用 AppIndicator 扩展。托盘不可用时禁用隐藏，托盘服务消失时自动恢复窗口。

`--no-gui` 始终优先（直接作为 daemon 运行，不装配窗口）。壳正常退出时只对本次自启的 daemon 发送 `POST /api/shutdown` 优雅停机并等待退出；探测到的已有 daemon（例如手动 `--no-gui` 或另一壳拉起）不会被停止。壳被强杀/崩溃时 daemon 独立继续运行，重新打开壳会探测接管。

```bash
./build/entry/MaaWeb --no-gui --skip-core               # Stub 模式（无 core 开发）
./build/entry/MaaWeb --no-gui --core-dir /path/to/core  # 指定真实 core 目录
./build/entry/MaaWeb --no-gui                           # 自动探测 core（失败降级 Stub）
```

默认监听 `http://127.0.0.1:9527`（loopback 免 token），浏览器打开该地址即可。其他参数：`--listen host:port|port|host`、`--token`、`--config`、`--log-level`。首次启动会在可执行文件同目录生成 `config/maaweb.json` 并写入随机 token；数据根目录（配置、`logs/` 主日志、`debug/events.log` 事件日志、`cache/`）均位于可执行文件同目录。监听非回环地址时须提供 token（`?token=` 或 `Authorization: Bearer <token>`，前端远程冷开由门页引导输入）。Debug 构建可设 `MAAWEB_DEBUG_NO_AUTH=1` 临时跳过 `/api` 与 `/ws` 鉴权（启动日志告警；发布构建忽略该变量），仅用于本地调试。

`maaweb-native-tests` 使用真实 MaaCore 验证 Adapter 安全子集、公招词典、干员目录、物品目录和基建方案，无需连接设备。将 `MAAWEB_TEST_CORE_DIR` 指向包含平台动态库、运行依赖和完整 `resource/` 的发布目录即可启用。未设置或为空时，CTest 将该组标为 `Skipped`。

```bash
MAAWEB_TEST_CORE_DIR=/path/to/core ctest --test-dir build
```

## 发布构建（前端资源嵌入）

先 `pnpm build` 产出 `front/dist`，再开启嵌入选项配置（产物目录 `build-embed`）：

```bash
cd front && pnpm build && cd ..
cmake --preset vcpkg-embed   # MAAWEB_EMBED_FRONT=ON，BUILD_TESTING=OFF
cmake --build build-embed
```

如需测试嵌入构建，配置时使用 `cmake --preset vcpkg-embed -DBUILD_TESTING=ON`，构建后运行 `ctest --test-dir build-embed`。指定构建类型的嵌入预设为 `vcpkg-embed-debug`（`build-embed-debug`）和 `vcpkg-embed-relwithdebinfo`（`build-embed-relwithdebinfo`）。

`front/dist` 缺失或残缺（无 `index.html`）时 configure 直接报错。嵌入构建的页面由 `libMaaWebUI` 内存 FS 直接服务，无需旁置静态目录；`MAAWEB_FRONT_DIR` 环境变量可强制指回文件系统目录（指向不存在即拒启），用于不重编 C++ 替换前端调试。

### Windows x64 增量包

在 Visual Studio x64 开发环境中，从仓库根目录执行：

```powershell
pnpm --dir front install
pnpm --dir front build
cmake --preset windows-release
cmake --build build-windows-release
cmake --install build-windows-release
cmake --build build-windows-release --target package
```

安装目录为 `build-windows-release/install/`。CPack 单独暂存同一组文件，生成 `build-windows-release/MaaWeb-v<版本>-win-x64.zip`。版本取自 `webui/include/main/version.h` 的 `kWebUiVersion`。

1. 准备可写的原版 Windows x64 MAA 目录，确保系统已安装 x64 VC++ Redistributable 和 WebView2 Runtime。
2. 退出 MaaWeb 窗口及后台 daemon。将 ZIP 直接解压到含 `MaaCore.dll` 和 `resource/` 的目录，保留原版 `MAA.exe`。本机构建也可直接执行 `cmake --install build-windows-release --prefix D:/MAA`。
3. 运行 `MaaWeb.exe`。未设置 `MAA_CORE_DIR` 时自动使用同目录的核心。原版仍可通过 `MAA.exe` 启动。

包内仅有 `MaaWeb.exe`、`MaaWebUI.dll` 和 `MaaWebDesktop.dll`。专用预设通过 `x64-windows-static-md` 静态链接第三方库，避免原版启动器拒绝未知 DLL。请勿将普通开发构建的依赖 DLL 一并复制到原版目录。

### Linux x86_64 增量包

在 Linux x86_64 上准备好 `VCPKG_ROOT`、Ninja、pkg-config、GTK 3 和 WebKitGTK 4.1 开发文件。从仓库根目录执行以下命令。

```bash
pnpm --dir front install
pnpm --dir front build
cmake --preset linux-release
cmake --build build-linux-release
cmake --install build-linux-release
cmake --build build-linux-release --target package
```

安装目录为 `build-linux-release/install/`。CPack 生成 `build-linux-release/MaaWeb-v<版本>-linux-x86_64.tar.gz`。两者根目录都只有 `MaaWeb`、`libMaaWebUI.so`、`libMaaWebDesktop.so`。

将官方 Linux x86_64 tar.gz 解压到可写目录（以下以 `~/maarel` 为例），确认目录内有 `libMaaCore.so` 和 `resource/`。退出 MaaWeb 窗口及后台 daemon 后，任选一种方式安装或升级。

```bash
# 解压增量包，按实际版本替换文件名
tar -xzf build-linux-release/MaaWeb-v0.1.0-linux-x86_64.tar.gz -C "$HOME/maarel"

# 本机构建后也可直接安装
cmake --install build-linux-release --prefix "$HOME/maarel"
```

运行 `~/maarel/MaaWeb` 开窗，或运行 `~/maarel/MaaWeb --no-gui` 仅启动服务。入口通过 `$ORIGIN` 查找两个共享库，无需设置 `LD_LIBRARY_PATH`。未设置 `MAA_CORE_DIR` 时自动装载同目录核心，可通过 `/api/status` 确认 `core_mode` 为 `native`。原版 `maa` 和用户配置均保留。

运行环境需提供与构建时匹配的 GTK 和 WebKitGTK（默认 GTK 3、WebKitGTK 4.1），包括 `--no-gui` 模式。构建机的工具链会影响所需的 glibc 和 libstdc++ 版本。在 Arch Linux 等较新系统构建的包可能无法在旧发行版运行，跨发行版分发前请在目标环境验证。

## core 装载

daemon 启动时按以下顺序查找 MaaCore：

1. `--core-dir <dir>` 启动参数（显式指定时**独占**：该目录探测或装载失败将拒绝启动，不做静默回落）
2. `MAA_CORE_DIR` 环境变量指定的目录
3. 可执行文件同目录

目录内应含 `MaaCore.dll` / `libMaaCore.so` 与 `resource/` 子目录。注意 `AsstLoadResource` 接收的是 resource 的**上级目录**。任一环节失败将给出结构化报错（缺哪个路径、怎么修）；自动探测命中但装载失败时降级 Stub 并警告（`GET /api/status` 的 `core_mode` 如实上报 `native` / `stub`）。无 core 环境可用 `--skip-core` 以 Stub 驱动开发与测试。

## 计划

现行计划与决策记录见 `docs/plan/`：

- `000-overview.md`：定位与决策记录
- `001-architecture.md`：架构与 API
- `002-mvp.md`：MVP 里程碑与完成状态
- `003-backlog.md`：P1/P2 与非目标
- `004-connection-settings.md`：连接设置页对标 MaaWpfGui 的对齐计划
