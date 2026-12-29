# 021 重构审查 · 已完成项归档（T1–T2）

> 来源：[021 重构审查报告](../021-refactor-1.md)。完成日期：2026-12-30。

## 完成记录

| 条目 | 提交 | 结果 |
| --- | --- | --- |
| T1 | `2312998` | 目录探测、Native `user_dir` 和公招词典测试共用 `test_util.h` 的 `TempDir`。随机生成目录名，仅接管本次成功创建的目录，析构时自动清理。Native 实例先于临时目录销毁。 |
| T2 | `9271c43` | 同一测试程序注册为 `maaweb-tests` 和 `maaweb-native-tests` 两个 CTest 项。后者集中运行真实 Adapter 契约和公招资源测试，未设置 `MAAWEB_TEST_CORE_DIR` 时返回 77，由 CTest 标为 `Skipped`。显式指定空值、错误目录或缺少必需资源时失败。默认组覆盖 `lib_missing` 和 `dlopen_failed`。 |

为支持跳过退出码，doctest 入口移至 `test_main.cpp`，同时删除 T5 中的 `CHECK(true)` 冒烟用例。T10 的其余辅助函数合并仍在原报告跟踪。

## 验证

- Linux 开发构建和开启测试的嵌入构建在同一临时根目录并发运行。`strace` 确认两次目录探测使用不同路径，两个真实 MaaCore 实例分别创建 `debug/` 与 `cache/`，退出后无临时目录残留。
- 未设置 `MAAWEB_TEST_CORE_DIR`：两套构建的默认组通过，Native 组均显示 `Skipped`。单独运行两个 `CoreNative::load` 负向用例，确认缺库与文本假库分别返回预期错误码。
- 显式传入空值或不存在的路径：Native 组均失败，CTest 返回 8。单独用缺少 `resource/recruitment.json` 的目录运行真实公招用例，断言失败并打印缺失路径。
- `MAAWEB_TEST_CORE_DIR="$HOME/maarepl"`：两套构建均通过默认组（114 个用例）和 Native 组（2 个用例）。真实 MaaCore 已装载，验证了假 adb 连接失败回调及国服、英文公招词典。未连接真实设备，未在 Windows 或 macOS 实测。

---

## 原审查条目存档

### T1. 目录探测与 Native 测试使用固定临时目录
- **严重度：高｜修复风险：低**
- **减法方案**：`test_core_adapter.cpp` 的平台库名已随 C23 统一。探测目录和 Native 的 `user_dir` 仍应改用随机唯一、RAII 自动清理的 `TempDir`，避免并发测试共享 core `cache/`、`debug/`。

### T2. 环境门控“跳过即 PASS”，连环境变量给错路径也静默 PASS，制造假绿
- **严重度：高｜修复风险：低**
- **位置**：`webui/tests/test_core_adapter.cpp:565-571`；`webui/tests/test_recruit_tags.cpp:462-472`。
- **证据**：未设 env 时 `return`（recruit 连 `[SKIP]` 打印都没有），doctest 计为 passed、报告 `0 skipped`；recruit 测试在 env 已设但 `recruitment.json` 不存在时同样直接 `return` 通过。默认 CI 下 `CoreNative` 几乎从未实例化。
- **减法方案**：
  - env 一旦显式给出，`REQUIRE(probe.found)`、`REQUIRE(is_regular_file(recruitment.json))`，配置错必须失败。
  - 未设 env 的 Native 契约用例若希望 CTest 如实显示跳过，可拆一个独立的 `maaweb-native-tests` 小可执行文件配 CTest `SKIP_RETURN_CODE`；不必为此把全部 doctest 拆成多进程（避免 Native 全局状态被多进程反复装载）。
  - 给默认测试补 2 个**不需要真 MaaCore** 的 `CoreNative::load` 负向测试：不存在的库路径 → `code=="lib_missing"`，临时文本假动态库 → `code=="dlopen_failed"`。这让 `CoreLoadResult.code` 的契约真正被测到。
