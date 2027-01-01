# 022 · 共享库装载检查事项（对标 MaaWpfGui / MaaAppHostStub）

> 基准：`MaaAssistantArknights/src/MaaWpfGui/Main/Bootstrapper.cs`、`Main/AsstProxy.cs`、`Views/Dialogs/ErrorDialogView.xaml.cs`、`Utilities/BadModules.cs`、`src/MaaAppHostStub/MaaAppHostStub.cpp`。
> 现状：`probe_core_dir` 探测目录，`CoreNative::load` 装载动态库；`DaemonApp` 负责选择 Adapter，`entry` 选择启动模式。
> 复选框只跟踪 MaaWeb 进度。新增检查落地时同步[架构说明](001-architecture.md)与[里程碑](002-mvp.md)。

## 目标

把原版 MAA 在「业务主体启动前」和「共享库装载期」的检查机制梳理清楚，挑出适合 MaaWeb 架构的部分，避免两类静默失败：

1. **entry 阶段**：`MaaWeb` 链接的 `MaaWebUI` / `MaaWebDesktop` 共享库缺失、依赖不全、位数不匹配、ABI 不配套时，OS 动态加载器在 `main` 之前退出，CLI 解析、日志、友好提示全部执行不到。
2. **core 阶段**：`MaaCore` 装载失败时诊断信息不足，用户和远程前端不知道缺什么、怎么修。

## 上游实现参考

- **启动环境**：`Bootstrapper.VerifyStartupEnvironment` 检查 `resource/` 和 `MaaCore.dll`，预览模式跳过 core 文件检查和加载探测。`UnknownDllDetected` 扫描安装目录中的未知 DLL，Debug 和构建输出目录跳过扫描。
- **依赖诊断**：`Bootstrapper.IsVCppInstalled` 尝试加载并释放 `MaaCore.dll`。失败时引导安装 VC++ 运行库，但其他依赖缺失、架构不匹配或库损坏也可能导致失败。
- **异常分类**：`ErrorDialogView.IsAssemblyOrNativeLibraryLoadFailure` 识别库加载和入口点错误；`IsMovedExeOutOfFolderException` 根据缺少 core 或资源目录的异常消息判断用户是否单独移动了可执行文件。
- **资源与实例**：`AsstProxy.LoadResource` 检查主资源、缓存、外服和 PC 资源目录，向 `AsstLoadResource` 传入各 `resource/` 的上级目录。`AsstProxy.Init` 在资源加载或创建实例失败时调用 `Bootstrapper.MarkResourceBroken` 并提示修复。
- **运行环境**：`Bootstrapper.VerifyInstallLocation` 检查安装位置，`IsWritable` 试写临时文件。`BadModules.CheckAndWarnBadInjectedModules` 检查可能影响 WPF 渲染的注入模块。

打包版原生启动器 `MaaAppHostStub.cpp` 的 `wWinMain` 在加载业务库前检查必需文件和目录的类型，区分临时目录运行与单独移动可执行文件。启动器静态链接 CRT，在依赖缺失时仍能提示修复方法并尝试写入诊断日志。

## MaaWeb 现状

已覆盖：

- [x] `probe_core_dir`：检查目录、平台动态库与 `resource/`，`CoreDirProbe::detail` 汇总缺件和修复指引
- [x] [CoreNative::load](../../webui/src/core/core_native.cpp)：`LoadLibraryW` / `dlopen(RTLD_NOW | RTLD_LOCAL | RTLD_DEEPBIND)`（Linux），解析 17 个必需导出符号，缺失时列出符号名
  - Linux 需要 `RTLD_DEEPBIND`：entry 启动时已通过 `MaaWebDesktop` 加载 GTK/WebKit 及系统 `libjpeg.so.8`，而 MaaCore 自带的 OpenCV 内嵌了另一份 libjpeg（实测 `JPEG_LIB_VERSION` 62 vs 系统 80）。不加时 OpenCV 的 `jpeg_*` 符号被系统库插入，Copilot 进入战斗保存 `debug/map` 调试图会在 `jpeg_CreateCompress` 版本校验处崩溃（2027-01-01 真机复现，`save_map` 线程 `siglongjmp` SIGSEGV）。2027-01-02 真机复测 Copilot 正常保存 `debug/map` JPEG 并完成，修复生效；其他与系统库同名符号（libpng/zlib/webp 等）仍属于同类风险，后续真机复测继续观察。
- [x] `AsstSetUserDir` / `AsstLoadResource` / `AsstCreateEx` 每步失败返回结构化错误码（`lib_missing` / `dlopen_failed` / `symbol_missing` / `set_user_dir_failed` / `resource_load_failed` / `create_failed`），禁止半初始化
- [x] 降级链：显式 `--core-dir` 失败拒启；自动探测命中后装载失败警告降级 Stub；`--skip-core` 显式 Stub；`GET /api/status` 上报 `core_mode`
- [x] 永不 `dlclose`（D20），析构只 `AsstStop` + `AsstDestroy`

缺口：

- [ ] Windows `LoadLibraryW` 失败时 `detail` 只有 `GetLastError=N`，无系统错误文本与分类提示（缺 VC++ runtime / 位数不匹配 / 依赖 DLL 缺失）
- [ ] `--core-dir` / `MAA_CORE_DIR` 指向 exe 同目录以外时，Windows 默认搜索顺序不保证解析 core 同目录的兄弟依赖 DLL（Linux 依赖 `$ORIGIN` RUNPATH）
- [ ] 数据根目录（`AsstSetUserDir` 及 core 写 `cache/`、`debug/`）无启动前可写性预检
- [ ] 自动降级 Stub / 装载失败原因只进日志，`/api/status` 只有 `core_mode`，前端不知道“为什么降级、怎么修”
- [ ] entry 链接期依赖 `MaaWebUI` / `MaaWebDesktop`：共享库缺失或依赖不全时在 `main` 前被 OS 加载器终止，无应用日志；`--no-gui` 同样受影响
- [ ] entry 与共享库之间无 ABI / 版本握手，旧库残留或部分更新只能靠符号解析失败或运行时崩溃暴露

## 检查事项与移植取舍

### P0 · core 装载诊断（`webui/src/core/core_native.cpp`）

- [ ] **不做独立预检**：不照搬 `LoadLibrary(MaaCore.dll)` → `FreeLibrary` 探针，避免 core 静态初始化执行两遍，也与 D20 不卸载冲突；直接增强 `CoreNative::load` 的失败信息
- [ ] Windows：`FormatMessageW(GetLastError())` 取系统错误文本，并按错误码补充提示：
  - `126 ERROR_MOD_NOT_FOUND`：依赖 DLL 缺失或 VC++ 运行库未安装（提示安装 VCRedist 2015+ x64，检查 core 同目录的 onnxruntime / opencv 等）
  - `193 ERROR_BAD_EXE_FORMAT`：位数 / 架构不匹配（x64 / arm64）
  - `127` / `1114` 等：入口点或初始化失败，指向损坏或不配套的 core
  - 保留现有“检查依赖 DLL 是否齐备、位数是否匹配（x64）”文案并细化
- [ ] Linux / macOS：保留 `dlerror` 原文，提取缺失的 `lib*.so` / `dylib` 名称并提示 `ldd` 检查或放到同目录
- [ ] 错误码映射抽成纯函数，便于单测

### P0 · Windows 依赖搜索路径限定（`webui/src/core/core_native.cpp`）

- [ ] 改用 `LoadLibraryExW(path, nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS)`：依赖优先从 core 自身目录解析，同时缩小当前目录 / PATH 的 DLL 放置面
- [ ] 用真实 Windows core 验证装载（`--core-dir` 指向非 exe 同目录且依赖同目录的场景）
- [ ] 不移植原版未知 DLL 白名单扫描：白名单与 .NET 运行时组成强绑定，MaaWeb 组成不同、跨平台无对应物、误报高；需要时最多非致命 warning 入日志

### P0 · 数据目录可写性预检（`DaemonApp::start` 调用 `CoreNative::load` 前）

- [ ] core 装载前检查数据根目录（及配置 / 日志 / `cache/` / `debug/` 所需目录）可创建临时文件并删除；失败给出“哪个路径、为什么需要写权限、怎么修”
- [ ] 不移植原版安装位置黑名单（Windows + 更新器语境）；用可写性预检替代

### P0 · 装载失败原因上报（`DaemonApp`、[http::bind_control_api](../../webui/src/http/http_api_control.cpp) 的 `GET /api/status`、前端）

- [ ] `status` 增加降级 / 失败原因字段（如 `stub_reason` 与 `core_load_error: { code, detail } | null`），区分 `skip_core` / `core_not_found` / `load_failed` / `resource_load_failed` / `create_failed`
- [ ] 前端 Stub 横幅展示原因与修复指引，而不是只显示“演示模式”
- [ ] 日志保留完整内容；status 只返回可读摘要（含本地路径，非回环已有 token 保护）

### P0 · entry 薄启动器（`entry/src/main.cpp`、`entry/CMakeLists.txt`、`webui` / `desktop` 导出）

崩溃日志格式化与处理器已抽到顶层 `common/crash`（静态库 `MaaWebCrash`），entry 与 webui 可直接使用；entry 解除共享库链接依赖后，可在进入 `main` 后、加载业务库前安装它。系统加载器阶段的失败仍发生在这之前，不能由此覆盖。

- [ ] entry 解除对 `MaaWebUI` / `MaaWebDesktop` 的链接期依赖，改为运行时显式加载：
  - Windows：`LoadLibraryExW(full_path, nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS)`
  - POSIX：`dlopen(full_path, RTLD_NOW | RTLD_LOCAL)`
- [ ] 共享库导出纯 C ABI 入口（如 `extern "C" int maaweb_ui_main(int argc, char** argv)` 或扁平 C 结构体），不跨动态库边界传 C++ std 类型
- [ ] 按模式加载：`--no-gui` 只加载 `MaaWebUI`；默认 GUI 模式加载 `MaaWebDesktop`，daemon 子进程加载 `MaaWebUI`；缺失 desktop 库不拖累 headless
- [ ] 启动前哨兵检查（对照 MaaAppHostStub）：
  - 用平台 API 取自身路径（`GetModuleFileNameW` / `/proc/self/exe` / `_NSGetExecutablePath`），不依赖 `argv[0]` 或 cwd
  - 检查所需共享库存在且为文件（`MaaWebUI`；GUI 模式另查 `MaaWebDesktop`）
  - 非嵌入构建检查前端目录；发布嵌入构建不需要
  - 不把 MaaCore 当硬哨兵（`--skip-core` 与自动降级 Stub 是既定设计，由 `probe_core_dir` 诊断）
  - 可选：临时目录 / 压缩包内直接运行检测，提示“完整解压到独立目录，不要只移动 MaaWeb.exe”
- [ ] ABI / 版本握手：共享库导出 `extern "C" uint32_t maaweb_ui_abi_version()` / `maaweb_desktop_abi_version()`，entry 比对编译期期望值；不匹配报“共享库与主程序版本不一致，请完整解压/重新安装”
- [ ] 符号解析失败报具体缺失符号，不进入业务逻辑
- [ ] 失败提示与诊断：
  - Windows：entry 静态链接 CRT（`MSVC_RUNTIME_LIBRARY "MultiThreaded"`），缺 VC++ 运行库时仍能调用 `MessageBoxW`；按 `GetLastError()` 区分 126 / 193 / 127 / 1114 并给出安装 VC++ / 完整解压 / 检查同目录等提示
  - Linux / macOS：stderr 明确错误 + 尽力写 exe 同目录诊断日志（如 `debug/entry.log`）；GUI 模式可尽力调用系统原生对话框（zenity/kdialog、osascript/NSAlert），失败退回 stderr
  - 日志写入尽力而为，失败不阻塞退出；不在随机目录创建目录
- [ ] 测试：entry 哨兵 / 路径解析 / ABI 校验做纯逻辑用例；手工删库或使用错误位数库冒烟验证失败路径

### P1 · 后续

- [ ] 资源分片检查（外服 `global/<client>/resource`、`platform_diff/PC`）随客户端切换 / 连接设置（`004-connection-settings.md`）落地，不塞进 core 装载探测
- [ ] 资源损坏与 Core 初始化失败的修复 / 重载入口，随资源更新或客户端切换功能落地
- [ ] 若后续支持目录分发前端，把前端目录、配置文件目录纳入 entry 哨兵

### 不移植

- 原版独立 `LoadLibrary` + `FreeLibrary` 预检（与 D20 不卸载及避免静态初始化重复冲突）
- 未知 DLL 白名单扫描（Windows + .NET 运行时常量；用 `LoadLibraryEx` 限定搜索路径替代）
- VC++ 自动安装脚本 / `DependencySetup_依赖库安装.bat`（属于安装器职责，MVP 不做更新器；只保留错误文案指引）
- BadModules 注入模块检测（WPF 渲染栈问题；MaaWeb daemon 无 WPF，桌面壳为 WebView）
- 安装位置黑名单（Windows + 更新器语境；用可写性预检替代）
- 异常消息字符串匹配（沿用结构化 `CoreLoadResult.code`）
- 拆成「stub exe + 本体 exe」或静态链接两共享库（违背 D3 单二进制两套装配栈与 SHARED 库边界）
- Windows `/DELAYLOAD` 方案（仅 Windows、依赖延迟加载异常机制，不如显式 `LoadLibrary` 可控）

## 验收要点

- [ ] `--core-dir` 指向缺少依赖 DLL / 位数不匹配的 core 时，`detail` 给出系统错误文本 + 分类修复提示；自动探测失败降级 Stub 后 `/api/status` 可看到原因
- [ ] `--core-dir` 指向非 exe 同目录、依赖同目录的 Windows core 可正常装载
- [ ] 数据根目录不可写时启动前给出明确错误（而不是 core 侧模糊失败）
- [ ] 删除 `MaaWebUI` / `MaaWebDesktop` 共享库或使用错误位数库时，entry 给出可操作提示并返回非零退出码，且不进入业务逻辑；`--no-gui` 在 desktop 库缺失时仍可运行
- [ ] 共享库 ABI 版本不匹配时被 entry 拦截
- [ ] 现有 Stub / Native 契约测试与 `MAAWEB_TEST_CORE_DIR` 门控子集保持通过
