# 021 重构审查 · 已完成项归档（T7、T9、T10）

> 来源：[021 重构审查报告](../021-refactor-1.md)。完成日期：2026-12-30。

## 完成记录

- **T7 `bf4bd0f`**：用响应表覆盖壳探测分类，补齐 403、缺少任一标识字段、其他 503 和停机请求的 4xx/5xx。通过本地 HTTP 服务核对探测与停机请求的 Bearer 头，验证 IPv6 通配监听生成 `http://[::1]:9123/`。配置缺失时不创建父目录的检查并入目标解析用例。
- **T9 `8c45a15`**：向 Stub 注入启动前清空失败，确认未追加、未登记、未运行。成功路径预置残留任务并核对实际执行顺序；追加或启动失败后，用再次启动被拒绝验证队列已清空。配置拒启按 `InitResult.ok` 判断，去掉对中文日志子串的依赖。
- **T10 `c8806f9`**：在 `webui/tests/test_util.h` 共享临时目录、文件读写、配置构造、回调收集和 Stub 连接等工具。按调用 ID 等待连接结果，直接检查 `connected()`；任务结束仍先等事件，再等 `running()` 复位。任务条目结构、参数错误和合法参数透传改为表驱动，保留单一测试可执行文件。

## 验证

- Linux `build`、`build-embed` 均构建成功。设置 `MAAWEB_TEST_CORE_DIR="$HOME/maarepl"` 后，两套构建各通过默认组 114 个用例和真实 Native 组 2 个用例。Native 组实际执行了 MaaCore 契约安全子集和真实公招资源测试。
- `build` 的壳探测与任务执行测试连续运行 30 轮通过。此次仅修改测试与文档，未连接真实设备，未在 Windows 或 macOS 实测。

---

## 原审查条目存档

### T7. `test_shell_target.cpp` 复制粘贴多，却没测鉴权头和关键分类分支
- **严重度：中｜修复风险：低**
- **位置**：`webui/tests/test_shell_target.cpp:65-73,204-293`；被测 `webui/src/main/shell_target.cpp:62-69,126-175,190-195`。
- **证据与减法**：5 段几乎相同的 `ProbeServer` 构造代码各测一个响应，而 `direct_target` 永远 `token=""`，导致 `Authorization: Bearer` 分支从未被测；`403`、合法 JSON 但缺 `webui_version`/`core_mode` 的 `Foreign`、非 `core_not_ready` 的 503、`/api/shutdown` 返回 4xx/5xx、IPv6 `::` URL 方括号也都未测。`:204-212` 单测 `read_config_readonly` 缺失路径又被前面的 `resolve_shell_target` 缺失用例重复覆盖。
- **减法方案**：5 段合成 `{status, body, expected_kind}` 表驱动循环，用省下的行数补齐上述分支并断言服务端收到的 `Authorization` 头；删掉 `:204-212` 重复用例。

### T9. 断言钉死内部实现次数、纯测试字段和仅供人读的中文日志文案
- **严重度：低｜修复风险：低**
- **位置**：`webui/tests/test_task_executor.cpp`、`webui/tests/test_config.cpp`。
- **证据与减法**：
  - 启动失败路径断言 `result.appended == 1/2`（见 C27）和 `clear_calls == 1/2`：业务契约是“失败后 core 待跑队列已清空”，同测试后两行用 `stub.start()==false` 已经验证了行为；精确清空次数断言只会妨碍简化回滚代码。删次数断言、保留状态断言。
  - `test_config` 断言 `error` 包含 `"不支持的配置版本"`、`"备份不可用"`，而 001 明确 `error` 仅供日志。改为断言稳定的 `InitResult.ok == false`（或在 InitResult 引入稳定 reason 时断言它），不要为测试增加新 wire 码。
- **补测**：注错 Stub 增加 `fail_clear` 补一条启动前 `clear_tasks()` 失败不追加任务的用例。

### T10. 测试辅助设施五份复制、用例块复制粘贴，淹没真正的业务断言
- **严重度：低｜修复风险：低**
- **位置与减法**：
  - `test_config.cpp`、`test_shell_target.cpp`、`test_tasks.cpp`、`test_start_coordinator.cpp` 仍各自定义 `TempDir`/`make_temp_dir`，可复用 [T1](021-refactor-1-t1-t2.md) 提取的 `webui/tests/test_util.h`。
  - `Collector` 在 `test_core_adapter.cpp` 与 `test_task_executor.cpp` 近乎逐字重复；`eventually_true` 三份、`fast_stub` 两份、`write_text/make_doc` 两份。共用辅助函数也收进 `test_util.h`。C6 修复后可删掉 Stub 连接成功路径上的 `eventually_true(connected)`，但 `running()` 异步收敛仍保留 condvar 等待。
  - `test_tasks.cpp:254-295`、`:327-458` 十几个手抄 `{}` 块压成 `{type, params, field, reason}` 表驱动循环（`test_config.cpp:250-297` 已有现成范式）。
  - 单可执行文件保留即可（避免 Native 全局状态被多进程反复装载），无需为了 `ctest -R` 盲目接 `doctest_discover_tests`。
