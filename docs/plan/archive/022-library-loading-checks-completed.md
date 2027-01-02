# 022 · 共享库装载检查与 Linux 验证记录

> 归档自[现行计划](../022-library-loading-checks.md)。当前接口与配置以[架构说明](../001-architecture.md)为准。

## 已覆盖的装载检查

- [x] `probe_core_dir`：检查目录、平台动态库与 `resource/`，`CoreDirProbe::detail` 汇总缺件和修复指引
- [x] [CoreNative::load](../../../webui/src/core/core_native.cpp)：`LoadLibraryW` / `dlopen(RTLD_NOW | RTLD_LOCAL | RTLD_DEEPBIND)`（Linux），解析 17 个必需导出符号，缺失时列出符号名
  - Linux 需要 `RTLD_DEEPBIND`：entry 启动时已通过 `MaaWebDesktop` 加载 GTK/WebKit 及系统 `libjpeg.so.8`，而 MaaCore 自带的 OpenCV 内嵌了另一份 libjpeg（实测 `JPEG_LIB_VERSION` 62 vs 系统 80）。不加时 OpenCV 的 `jpeg_*` 符号被系统库插入，Copilot 进入战斗保存 `debug/map` 调试图会在 `jpeg_CreateCompress` 版本校验处崩溃（2027-01-01 真机复现，`save_map` 线程 `siglongjmp` SIGSEGV）。2027-01-02 真机复测 Copilot 正常保存 `debug/map` JPEG 并完成，修复生效；其他与系统库同名符号（libpng/zlib/webp 等）仍属于同类风险，后续真机复测继续观察。
- [x] `AsstSetUserDir` / `AsstLoadResource` / `AsstCreateEx` 每步失败返回结构化错误码（`lib_missing` / `dlopen_failed` / `symbol_missing` / `set_user_dir_failed` / `resource_load_failed` / `create_failed`），禁止半初始化
- [x] 降级链：显式 `--core-dir` 失败拒启；自动探测命中后装载失败警告降级 Stub；`--skip-core` 显式 Stub；`GET /api/status` 上报 `core_mode`
- [x] 永不 `dlclose`（D20），析构只 `AsstStop` + `AsstDestroy`
