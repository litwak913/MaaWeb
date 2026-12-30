# 021 重构审查 · 已完成项归档（C19）

> 来源：[021 重构审查报告](021-refactor-1.md)。完成日期：2026-12-30。

## 完成记录

提交 `8b98890` `refactor(webui): isolate shared library exports and gate tests with BUILD_TESTING (C19)`。

- `MaaWebUI` 和 `maaweb-tests` 共用 PIC 静态库 `MaaWebUIInternal`。路径和壳探测入口在测试中按普通函数编译，公招词典移除导出宏。
- `MaaWebUI` 仅导出 `entry` 使用的 5 个函数。Windows 使用显式 DLL 导入导出，Linux 和 macOS 结合默认隐藏可见性与链接器过滤，避免静态依赖的符号外泄。
- `BUILD_TESTING` 同时控制 vcpkg 的 `tests` 特性、doctest 查找和测试目标。开发构建默认开启，`vcpkg-embed` 发布预设默认关闭，可用 `-DBUILD_TESTING=ON` 覆盖。

## 验证

- Linux 开发构建和显式开启测试的嵌入构建均通过默认 CTest（未启用 Native）。再设置 `MAAWEB_TEST_CORE_DIR=~/maarepl` 全量运行，两套各通过 115 个用例、1648 条断言，独立临时目录的 MaaCore 日志确认 Native 子集实际执行。
- 全新目录按 `vcpkg-embed` 默认配置构建成功，vcpkg 未安装 doctest，Ninja 无 `maaweb-tests` 目标，CTest 注册数为 0。
- 三种构建的 `nm -D --defined-only` 结果均与 `entry` 引用的 5 个 `webui` 符号完全一致。`readelf -d` 确认两套测试程序都不依赖 `libMaaWebUI.so` 或 `libMaaCore.so`。
- 开发版与发布版均通过 `--no-gui --core-dir ~/maarepl` 冒烟：`/api/status` 为 `native`，首页分别来自目录和嵌入资源，公招词典可用，`POST /api/shutdown` 返回 202 后正常退出。
- Linux 上用 Clang 最小样例检查了 Windows COFF 导入导出和 Mach-O 符号过滤。未在 Windows 或 macOS 构建完整项目。**Windows MSVC 待维护者验证**：默认构建的测试链接及平台库名用例。

---

# 原审查条目存档

## Windows MSVC 补充验收（2026-12-30）

环境：Windows x64，MSVC 14.51（VS 18 Community），Ninja，Debug 构建（`build/`，`BUILD_TESTING=ON`），`D:\MAA` 提供真实 MaaCore（2026-12-18 构建）。验收基于工作区 MSVC 兼容改动（`CMakeLists.txt` 补 `/utf-8`、`NOMINMAX`，`options.h`、`logging.cpp`、`report_handler.cpp`、`slow_core.cpp`、`test_recruit_tags.cpp` 的编译适配，未提交）。

- **默认构建测试链接通过**：`cmake --build build` 成功，`maaweb-tests.exe` 直接链接 `MaaWebUIInternal` 静态库编译链接无报错。`dumpbin /dependents` 确认 `maaweb-tests.exe` 依赖列表不含 `MaaWebUI.dll` 与 `MaaCore.dll`。
- **共享库导出收敛符合预期**：`dumpbin /exports build/webui/MaaWebUI.dll` 仅含 5 个导出符号：`run_daemon`、`executable_path`、`resolve_shell_target`、`probe_daemon`、`request_daemon_shutdown`（`maaweb::webui` 命名空间修饰名），与 Linux `nm -D` 基线一致。
- **默认测试与平台库名用例通过**：未设 `MAAWEB_TEST_CORE_DIR` 时，`ctest --test-dir build --output-on-failure` 报告 `maaweb-tests` Passed、`maaweb-native-tests` 显式 `Skipped`（返回码 77）；直接运行 `maaweb-tests.exe` 为 177 用例通过、2887 断言通过（4 个 Native 用例被过滤跳过）。平台库名由 `core_paths.h` 的 `kCoreLibName`（Windows 为 `MaaCore.dll`）决定，`core 目录探测：齐备命中 / 缺件清单 / 人读修复指引` 用例在 MSVC 下实测通过。
- **Native 子集实测（已运行，非全通过）**：设 `MAAWEB_TEST_CORE_DIR=D:\MAA` 后——
  - 仅设环境变量、不将 `D:\MAA` 加入 `PATH` 时，`CoreNative::load` 报 `LoadLibraryW 失败（GetLastError=126）`：Windows 默认搜索顺序不含 core 目录的兄弟依赖 DLL，与 `docs/plan/022-library-loading-checks.md` 已记录的缺口一致，非 C19 回归。
  - 将 `D:\MAA` 加入 `PATH` 后重跑 `maaweb-native-tests`：MaaCore 成功装载，4 个 Native 用例中 3 个通过（78 断言中 77 通过），唯一失败为 `test_core_adapter.cpp:661` 的 `set_instance_option(TouchMode, "MaaFw")` 返回 `false`（当前 `D:\MAA` 副本 `AsstSetInstanceOption` 不接受该触控模式值），其余选项校验、任务参数契约与连接失败异步回传断言均通过。该差异属于 core 版本/构建能力差异，与 C19 导出和链接模型无关。

---

# 原审查条目存档

### C19. 共享库导出与测试链接模型跨平台不一致，测试目标无条件污染发布构建
- **严重度：中｜修复风险：中**
- **位置**：`webui/include/main/export.h`；`webui/CMakeLists.txt:40-44`、`:61-62`；`webui/src/resources/recruit_tag_catalog.h:39,48,53`；`webui/tests/CMakeLists.txt:15-23`。
- **证据**：
  - `entry` 在 Windows 只需 5 个导出符号（`run_daemon`、`executable_path`、`resolve_shell_target`、`probe_daemon`、`request_daemon_shutdown`），但测试直接链接 `MaaWebUI` 共享库并调用 `ConfigStore`、`StartCoordinator`、`WsFrameQueue` 等**未标导出宏**的类。Linux 因默认全符号可见掩盖了问题；MSVC 下默认构建（含 tests）大概率链接失败（静态推断，未在 Windows 实测）。
  - `RecruitTagCatalog` 单独被加上 `MAAWEB_UI_API` 暴露出“为了让测试链接，逐个往内部类贴导出宏”的补丁模式，而它根本不是 `entry` 的外部依赖。
  - Linux 下未设 hidden visibility，连 `libMaaWebUI.so` 内部静态链接的 Brotli 等符号也全部外泄到动态符号表。
  - `find_package(doctest)` 和 `add_subdirectory(tests)` 无条件执行，`MAAWEB_EMBED_FRONT=ON` 发布构建也强制编译测试。
- **减法方案**：把内部实现放进 PIC 的内部 STATIC/OBJECT 库，`MaaWebUI` 只导出 `entry` 需要的共享库入口；`maaweb-tests` 链接内部实现目标，测试消费类不再贴 `MAAWEB_UI_API`。CMake 引入 `include(CTest)` / `BUILD_TESTING` 开关（默认 ON 保持现有开发体验）。**不要只开 `-fvisibility=hidden`**，必须先处理测试链接目标。
