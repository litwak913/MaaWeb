# 021 · `webui` 重构审查报告（`remove-shit` 只读分析）

本次未修改仓库文件，`git status` 干净。审查覆盖 `webui` 自有代码、测试、CMake 与相关文档，并交叉核对了 `entry`、前端消费点和上游 MaaCore 行为。

## 验证基线与实测证据

- `build` 与 `build-embed` 下 `ctest` 均通过：100 个 doctest 用例、1270 条断言。
- 但 Native 契约测试**并未执行**：未设置 `MAAWEB_TEST_CORE_DIR` 时，测试函数直接 `return`，doctest 仍报告 `0 skipped`，`ctest` 报告 100% passed。
- 在 `/tmp/opencode` 隔离运行 daemon 与最小验证程序，复现了以下问题（临时文件已清理）：
  1. 连接状态下 `PUT /api/config` 同时修改 `game.client_type` 并传入非法 `listen.port`：接口返回 `400 config_listen_invalid`，但 `status.connected` 已从 `true` 变成 `false`。
  2. 启动配置文件写入 `{"version":1,"listen":123}`：daemon 抛出未捕获的 `nlohmann::json type_error.305`，退出码 `134`（SIGABRT）。
  3. 非回环来源请求中，真实 token 为 `abc` 时，携带 `abc + 256 个 'x'` 的 Bearer token 返回 `200`，错误短 token 返回 `401`。
  4. `POST /api/connect` 传入 `"touch_mode":123` 或 `"address":"   "` 均返回 `202`。
  5. 直接向 `CoreStub` 快速连续提交 21 次 `async_connect`，最终只收到 1 条 `AsyncCallInfo`。

下面各类内部均按**严重程度优先、同级修复风险从低到高**排序。修复风险指实施与回归风险，不是改动行数。

---

# 一、代码问题清单

> C1–C27 代码改动已完成并归档：[C1–C3](021-refactor-1-c1-c3.md)、[C4–C6](021-refactor-1-c4-c6.md)、[C7 与 T8](021-refactor-1-c7-t8.md)、[C8](021-refactor-1-c8.md)、[C9、C10 与 C14](021-refactor-1-c9-c10-c14.md)、[C11](021-refactor-1-c11.md)、[C12](021-refactor-1-c12.md)、[C13](021-refactor-1-c13.md)、[C15](021-refactor-1-c15.md)、[C16](021-refactor-1-c16.md)、[C17](021-refactor-1-c17.md)、[C18](021-refactor-1-c18.md)、[C19](021-refactor-1-c19.md)、[C20–C26](021-refactor-1-c20-c26.md)、[C27 队列启动错误与日志](021-refactor-1-c27.md)。上文保留原审查基线，C19 的 Windows MSVC 验收见第五节及 [C19 归档](021-refactor-1-c19.md)。

---

# 二、测试问题清单（与代码分开）

> T1–T10 已全部完成并归档：[T1–T2 临时目录隔离与 Native 测试门控](021-refactor-1-t1-t2.md)、[T3 自动启动失败与慢截图并发回归](021-refactor-1-t3.md)、[T4–T6 Stub 回放、任务描述符、公招候选与并发测试](021-refactor-1-t4-t6.md)、[T7、T9、T10 壳探测、队列回滚与共用测试工具](021-refactor-1-t7-t9-t10.md)、[T8](021-refactor-1-c7-t8.md)。

---

# 三、文档与注释问题清单（单独列出）

> D1–D9 已全部完成并归档：[D1–D5 文档事实、接口契约与里程碑校正](021-refactor-1-d1-d5.md)、[D6 计划编号、归档引用与注释清理](021-refactor-1-d6.md)、[D7–D9 架构契约、上游引用与头文件基线](021-refactor-1-d7-d9.md)。

---

# 四、不要当成“屎山”误删的防御与测试

这次审查有几处**看起来像多余防御，实则承担明确契约**，重构时务必保留：

1. **HTTP 先于 core 装载启动 + 启动窗口 `/api/status` 返回 503 `core_not_ready` 及对应的 `core_adapter == nullptr` 检查**（`daemon_app.cpp:131-219`、`http_api_control.cpp`）。这是为了在 Native 装载数秒窗口内先占住监听端口，让第二个壳探测到 `Starting` 并复用该 daemon，而不是再 spawn 一个注定 bind 冲突的进程（`shell_target.cpp:163-170`）。不要为了删空指针检查把 core 装载挪到 HTTP bind 之前；启动顺序已在 `daemon_app.h` 中校正。
2. **规则 2 与规则 3 核心红线已合规，别在清理时破坏**：
   - Native 仅运行时 `dlopen/LoadLibrary`，无构建期链接 MaaCore，析构不 `dlclose`，`disconnect` 重建实例不需重新 `LoadResource`。
   - 回调 trampoline 只把字符串交给 `EventBus::publish_raw` 拷贝入队，无 JSON 解析、无业务锁链、无 HTTP/IO。
3. **静态 SPA 壳放开、只鉴权 `/api` 与 `/ws` 是既定 D15 决策**，不是安全漏洞；手动 Stop 异步收敛、不发 `AllTasksCompleted`，以及 `clear_tasks` 回滚语义也都是明确契约，不要为了“同步状态整齐”改成阻塞 Stop 或伪造完成事件。
4. **高信噪比测试应保留**：
   - `test_ws_frame_queue.cpp` 全部 3 例；
   - `test_tasks.cpp` 的参数校验分支和描述符不含派生字段的断言；
   - `test_config.cpp` 的 `.bak` 恢复、`version` 不支持不采纳备份、写盘失败内存不变测试；
   - `test_task_executor.cpp` 的选区顺序、启动前清空失败与 append/start 回滚测试。

---

# 五、建议的重构落地批次（按收益/风险排序）

按以下批次独立推进，每批优先精简代码。各批次的验收记录均已归档：

1. ~~**第一批：修已复现的正确性 bug**~~（C1–C6、C9、C10、C14 及 `/api/shutdown` detach 线程补充项全部完成，见[第一批验收归档](021-refactor-1-batch-1.md)）。

2. ~~**第二批：精简结构，保持正常接口契约**~~（C7、C8、C11–C13、C15–C17、C20–C26 与 T8）。功能验收通过，生产代码及构建文件净减 659 行；原计划的行数指标按字面未达成，见[第二批验收归档](021-refactor-1-batch-2.md)。

3. ~~**第三批：边界与构建结构调整**~~
   - [C18 `bus` 与 `tasks` 解耦](021-refactor-1-c18.md)、[C19 共享库导出与测试构建分离](021-refactor-1-c19.md) 已完成。C19 于 2026-12-30 通过 Windows MSVC 验收（默认构建测试链接、平台库名用例、`MaaWebUI.dll` 导出集合与测试二进制依赖均核验通过），记录见 [C19 归档补充验收](021-refactor-1-c19.md#windows-msvc-补充验收2026-12-30)。

4. ~~**第四批：测试信噪比整治**~~（T1–T10 全部完成，归档索引见第二节；[T7、T9、T10 验收记录](021-refactor-1-t7-t9-t10.md)）。

5. ~~**第五批：文档与注释一次性对齐**~~（D1–D9 全部完成，归档索引见第三节；[D7–D9 验收记录](021-refactor-1-d7-d9.md)）。

另外，所有批次在报告/CI 输出中都应明确区分“Native 子集已运行通过”与“Native 子集未启用”。T2 已落地 `SKIP_RETURN_CODE 77` 与 `maaweb-tests` / `maaweb-native-tests` 拆分（见 [T1–T2 归档](021-refactor-1-t1-t2.md)），未设 `MAAWEB_TEST_CORE_DIR` 时 `ctest` 会明确报告 `maaweb-native-tests (Skipped)`；Windows MSVC 下亦实测确认。

---

# 归档说明（2026-12-30）

本报告全部批次（C1–C27、T1–T10、D1–D9）均已完成并归档，文件由 `docs/plan/021-refactor-1.md` 移入 `docs/plan/archive/021-refactor-1.md`，批内链接已改为同目录相对路径。
