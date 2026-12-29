# 021 重构审查 · 已完成项归档（D1–D5）

> 来源：[021 重构审查报告](../021-refactor-1.md)。完成日期：2026-12-30。

## 完成记录

| 条目 | 提交 | 结果 |
| --- | --- | --- |
| D1 | `e9fd376` | 更新协作手册和 README 的桌面进度、启动示例、上游路径与计划索引。测试清单指向 CMake 注册表。 |
| D2 | `6704b0e` | 确认保留当前链接方式：`--no-gui` 不开窗，仍需两个共享库及其链接依赖。同步壳的目标地址、token、停机范围与配置恢复规则。按模式加载留给[库加载计划](../022-library-loading-checks.md)。 |
| D3 | `67a98f9` | [架构文档](../001-architecture.md) 引用 Adapter 头文件，用表格说明方法约束。合并 WS 背压规则，明确 `async_call` 属于可靠帧。 |
| D4 | `884af04` | 确认关闭 M3，剩余真机验证单列在 [002](../002-mvp.md)。拆分 M4 已完成项与待办，清理队列运行态和全局客户端类型的过期描述。 |
| D5 | `9179f47` | 核对 20 个发布任务类型和 17 个必需导出符号，删除易过期的测试、词典和字段计数。修正控制接口、资源模块、探测测试与截图文案的引用。 |

## 验证

- Linux 的 `build`、`build-embed` 均构建通过。两套 CTest 均设置 `MAAWEB_TEST_CORE_DIR="$HOME/maarepl"`，默认组与 Native 组均通过。Native 实际执行了 Adapter 安全子集及真实公招资源测试，未连接设备或执行游戏任务。
- `./build/entry/MaaWeb --help` 可运行。`readelf` 确认主程序依赖 `MaaWebUI`、`MaaWebDesktop`，后者依赖 WebKitGTK。核对 `core::kTaskTypes`、`CoreNative::load` 与本地 `libMaaCore.so` 导出表，并检查 Adapter 方法覆盖、文档相对链接和 `git diff --check`。

---

## 原审查条目存档

### D1. `AGENTS.md` 进度与运行命令严重过期，会误导 agent 在无显示环境下启动 GUI，参考源码路径也算错
- **严重度：高｜修复风险：低**
- **位置与证据**：
  - `AGENTS.md:5,29,30` 写 M4 未装配、desktop 是占位、`entry` 两种模式都跑 daemon；实际 `entry/CMakeLists.txt:4` 链接 `MaaWebDesktop`，`entry/src/main.cpp:266-295` 默认走 spawn + `run_shell`，`desktop/src/shell.cpp` 已是完整 WebView 窗口。本文自己的 `AGENTS.md:35` 也已写 M4 落地，同文打架。
  - `AGENTS.md:55` 注释写“`--no-gui` 与默认行为相同，均直接运行 daemon”，照此操作默认会尝试打开 WebView。
  - `AGENTS.md:78` 仍只列 3 个测试文件，写“M3 任务队列测试接入时补入”，实际已有 11 个测试源文件。
  - `AGENTS.md:85` 基准根目录写 `~/Repo/MaaAssistantArknights/src`，随后 `:87` 写 `include/AsstCaller.h`、`:88` 写 `src/MaaWpfGui/...`，拼出来是 `src/include` 与 `src/src` 两个不存在路径。`:94` 现行计划索引漏掉 `005-library` 和 `011–020`。
- **最小减法**：更新进度为“M4 窗口/DevTools/entry 双栈与 `/api/shutdown` 已落地；托盘、缩托盘常驻、Copilot 待做”；同步 `desktop`/`entry` 表行、`:55` 命令注释、`README.md:3` 进度头；测试清单改为指向 `webui/tests/CMakeLists.txt` 而非手抄文件名；参考根目录去掉 `/src` 并标为本地示例路径；计划索引指向 `docs/plan/` 或补全文件名。

### D2. 架构事实来源 `001` 多处与代码/决策现状冲突（库加载拓扑、loopback、模块依赖、config）
- **严重度：高｜修复风险：低**
- **位置与证据**：
  - `docs/plan/001-architecture.md:31` 写“两个 SHARED 库按模式各取所需，`--no-gui` 不碰 desktop”。但 `entry` 同时 `DT_NEEDED` 链接两库，OS loader 在 `main` 前就会把 `MaaWebDesktop` 及 webview 依赖都加载；`005-library-loading-checks.md:74` 自己也承认 `--no-gui` 受 desktop 库牵连。
  - `AGENTS.md:35`、`001:20` 写壳与 daemon“只允许 loopback HTTP/WS”；实际 `webui/src/main/shell_target.cpp:25-32,103-110` 对显式非回环监听 host 直接用该 host 探测与拼窗口 URL，`test_shell_target.cpp:144-157` 专门验证连 `10.0.0.5`。
  - `001:49` 写 config“防抖落盘、版本号迁移”，实际是同步立即 `tmp+rename`、版本不识别直接拒启。
- **最小减法**：
  - 对“单二进制同时链接两 SHARED 库但声称按模式加载”需做一个明确裁决：要么修改 `000/001` 决策措辞承认“源码分支不调用 desktop，但 loader 当前同时装载两库（解耦见 library-loading 计划）”；要么真正运行时 `dlopen` desktop 库——不能只在文档里维持假象。
  - loopback 规则改写为真实策略（通配地址映射回环、显式非回环 host 按 host 连接并附 token），同步 `000`/D3 文字。
  - config 改为“同步原子落盘、`.bak` 滚动恢复与 version 校验拒启”。`http_api_*` 使用 `runtime_mutex` 的说明已随 C16 同步；`bus` 与 `tasks` 的依赖及事件流已随 [C18](021-refactor-1-c18.md) 对齐。

### D3. `001` 手抄 C++ 接口和 REST 契约已多处失真，继续双源维护只会更漂
- **严重度：高｜修复风险：低**
- **位置与证据**：
  - `001:60-98` 代码块漏了已上线的 `disconnect()`；`:91` 使用头文件里不存在的 `TaskType`，`:96` 使用不存在的 `Image`（实际是 `vector<uint8_t>`）；`:66,100` 说 `InstanceOptionKey` 在 `core/asst_msg.h`，实际在 `core/maa_core_adapter.h:29`（`asst/README.md:13` 和 `AGENTS.md:36` 反而写对）。
  - 可靠帧列表漏了 `async_call`，另一处背压描述已包含它。`/api/status` 的 503、Stop 异步收敛和 Copilot 占位路径已随 [C16](021-refactor-1-c16.md) 同步。
- **最小减法**：删掉手抄 C++ 声明块，改成“签名以 `maa_core_adapter.h` 为准 + 方法语义不变量表”；合并两处背压描述，保留含 `async_call` 的可靠帧列表。

### D4. 里程碑状态互相矛盾，`013` 保留 S1 前的“当前偏差”清单，照着改会让代码回退
- **严重度：高｜修复风险：低**
- **位置与证据**：
  - `002-mvp.md` M3 条目全部 `[x]`，但 `002:5`、`000:4`、`AGENTS.md:5`、`README.md:3`、`001:4` 仍写 M3 进行中/native 收尾进行中；`010:14` 写 M3 可关闭，`005-m3-frontend.md:3-4` 仍写“最后一条未勾选、010 进行中”。
  - `002-mvp.md:73` 明说窗口、DevTools、entry 双栈已落地，紧接着 `:75-76` 却仍是 `- [ ]`；`:76` 把待做托盘和已完成窗口混在一项里，`:80` 验收又混入“托盘重开可接管”。
  - `013-task-settings-linkage.md:75-81`“当前 MaaWeb 的偏差”仍声称“连接页存 `connection.client_type`、任务暴露 `client_type`、没有全局游戏设置”，而 S1 已全部落地并在 `:117-123` 打勾。按其“收敛步骤”改代码会直接回退刚完成的单源改造。
  - `011-taskqueue-parity.md:19,26` 也说运行态/队列消费“仍待做”，而同文 `:45-48` 已全部勾选。
- **最小减法**：由维护者一次性裁定 M3 里程碑口径（若 native 剩余链验收不再阻塞里程碑，就把残余验证单列为 unchecked 项并关闭 M3 状态），统一上述进度头；`002:75-76` 拆成已完成的 entry/窗口/DevTools 子项 `[x]` 与未完成的托盘/缩托盘 `[ ]`，删掉“已移除 `MAAWEB_DESKTOP_URL` 临时桥接”这类过程句；`013:75-81` 只保留 S2–S4 真正未做的剩余偏差，删已落地条目。

### D5. 精确计数与文件位置指针大面积过期（删数字比追着改数字更固实）
- **严重度：中｜修复风险：低**
- **位置与证据**：
  - Stub 类型数：`002:44` 写 19 型，实际 20；`core_native.cpp:220-238` 实际 **17** 个符号、装载步骤到 ⑦，而 `002:45` 和 `005-library-loading-checks.md:63` 仍写“16 符号、六段式”（`002:61` 自己又写了第 17 符号）。
  - 测试规模：`002:47` 写 `test_core_adapter` 13 用例、20 事件序列，当前是 17 个 `TEST_CASE`、事件预算 `3+12=15`；`010:7`/`011:55`/`002:62` 写 i18n 399/437 键，当前实测 **556** 键。
  - 错位文件指针：`004-connection-settings.md:4` 和 `005-library-loading-checks.md:101` 把 `/api/connect`、`/api/status` 位置写成 `main/daemon.cpp`（实际在 `http_api_control.cpp`）；`014-resource-data-api.md:62,74` 仍说“尚无 `resources/` 模块、目录名待决”，同文 `:199` 又说已落地；`015-outbound-http-queue.md:257` 提议补一条早已存在的 `Absent` 测试。
  - `004:24` 写 `ConnectConfig` 16 种下拉，`:43` 列了 17 项；`004:54` 待办要求补早已落地的 `screenshot_failed` i18n；`002:26` 还留着已修订的“鉴权覆盖静态、满丢最旧”旧结论。
- **最小减法**：删去用例数、键数、字段参数枚举计数等易腐数字（写“覆盖……契约”即可）；统一当前对外有语义的 20 型/17 符号事实；文件指针改指稳定符号（函数/类名）；清理已完成待办句。
