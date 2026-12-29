# 021 重构审查 · 已完成项归档（D7–D9）

> 来源：[021 重构审查报告](../021-refactor-1.md)。完成日期：2026-12-30。

## 完成记录

### D7 · 精简架构契约（`c09d875`）

- [架构说明](../001-architecture.md)的 REST 表保留请求、响应、关键约束和错误码。状态与启停、连接参数、队列校验和热更新按主题说明。任务字段与枚举指向注册表，展示规则指向前端布局定义。
- 按主题拆分 `subtask` 事件和长草页交互。将[公招 Tag 词典](../001-architecture.md#公招-tag-词典)的来源、存值、语言回退与缓存集中到一处：只解析 `tags`，不要求 `operators`；`labels` 包含多语言，无需传 `lang`。

### D8 · 稳定上游引用与验收记录（`af6387c`）

- 对照 MaaCore 与 MaaWpfGui 源码，将现行计划、适配器、测试和前端类型注释中的上游行号改为符号名。源码和测试只改注释。
- [M3 冒烟记录](../010-m3-frontend-wrapup.md)保留验证日期、范围及 MaaFw 手动启动游戏的限制。剩余真机验收统一在[里程碑](../002-mvp.md#native-真机待验不阻塞-m3)跟踪。
- [共享库装载检查](../022-library-loading-checks.md)分开呈现上游实现与 MaaWeb 进度，精简打包启动器细节。

### D9 · 核对 MaaCore 头文件基线（`b95aad8`）

- [头文件说明](../../../webui/include/core/asst/README.md)区分编译期声明和运行期加载，记录可复核的上游基线，删除个人路径。
- `AsstCaller.h`、`AsstPort.h` 与上游 `v6.23.5`（`c5a3115dd3`）及测试用 MaaCore 目录中的同名文件逐字节一致。对照本地上游 `0e0b59cabc`，仅 `AsstCaller.h` 缺少未使用的 `AsstEvalOcr` 声明及其注释。本次未改动头文件副本。

## 验证

- Linux 普通与嵌入构建均通过。两次 CTest 均设置 `MAAWEB_TEST_CORE_DIR="$HOME/maarepl"`，各通过 114 个默认用例和 2 个 Native 用例。Native 实际执行 Adapter 安全子集和公招词典验证，未连接设备或执行游戏任务。
- `pnpm check` 和 `pnpm build` 通过，分别提示 TypeScript `baseUrl` 弃用和 Vite 分块超过 500 kB。
- 架构文档的 17 个方法与路径组合保持不变，最长表格行由 1,910 个字符缩至 324 个。表格列数、文档相对链接和 `git diff --check` 检查通过。

---

## 原审查条目存档

以下行号和本地环境信息保留审查时的上下文。

### D7. 核心文档出现 1,200–1,800 字符的单行表格单元格
- **严重度：中｜修复风险：低**
- **位置与证据**：
  - 审查时的 `001-architecture.md:156` 单行约 1846 字符，把 `Roguelike` 24 个字段名和枚举候选从 `task_registry.cpp` 又抄一遍（前端 `param-layout.ts` 还有第三份展示信息）；`:157`（约 1661）、`:162`（约 1677）、`:161`（约 1195）同样把全部流程和错误码塞进一个表格格子。
  - 公招 Tag 词典的重复描述已随 [C16](021-refactor-1-c16.md) 精简，[里程碑](../002-mvp.md)、[任务队列](../011-taskqueue-parity.md)与[资源接口](../014-resource-data-api.md)指向[架构说明](../001-architecture.md)的接口契约。
  - `001-architecture.md:139`（约 1136 字符单段）、`:253`（约 1200 字符单段）、`:54` 同样主题混杂、切片代号（[任务设置联动](../013-task-settings-linkage.md)的 `S1`、[任务队列](../011-taskqueue-parity.md)的 `P2.0`）与现行契约交织。
- **最小减法**：
  - REST 表格单元格只保留“JSON 骨架 + 关键不变量 + 错误码”，删掉 `Roguelike` 字段/枚举抄写并指向 `task_registry`（或前端 descriptor 事实源），正文中的 `P2.0`/`S1` 批次代号去掉。
  - `:139` 按“负载结构 / ExtraInfo 与 Error / ProcessTask 过滤 / SwitchTheme”拆成 4 条短 bullet；`:253` 按“表单与布局 / 队列交互 / 保存与同步 / 自动连接与断开”拆短。
  - 精简公招词典契约时补入[任务队列计划](../011-taskqueue-parity.md)的两点说明：只解析 `tags`，不要求 `operators`；`labels` 为多语言表，无需传 `lang`。

### D8. 上游精确行号引用、个人机器冒烟流水账、[共享库装载检查](../022-library-loading-checks.md)用 `[x]` 冒充已完成与 `.NET` 无关细节
- **严重度：中｜修复风险：低**
- **位置与减法**：
  - 上游行号引用：`Assistant.cpp:707-744`、`:330`、`:176-259`、`AdbController.cpp:1338` 等（分布在 `001-architecture.md:104`、`002-mvp.md:44-45`、多个 core 源码注释与测试注释中），上游一同步就漂。统一改为“`Assistant` 停止逻辑 / `Assistant::append_task`”这类文件+符号引用。
  - `docs/plan/010-m3-frontend-wrapup.md:5-12` 堆积个人机器细节（`/run/user/1000/wayland-1`、理智 `148→142`、精确到 0.1s 的耗时、具体掉落材料）和 5 行已完成的“改了哪个文档哪句话” checklist。压缩为 3–4 行结论：已验哪些链、因 `MaaFw` 限制使用 `start_game_enabled=false`、尚待验证哪几项及日期；剩余验收项归入[里程碑](../002-mvp.md)一处跟踪。
  - `002-mvp.md:6` 一句约 717 字符的“追加……原追加：……”补丁套娃，拆成两条事实或直接删（[架构说明](../001-architecture.md) REST 表已有完整契约）。
  - `docs/plan/022-library-loading-checks.md`：`:5` 写“尚未实现”，`:14-56` 原版 WPF 调研事实却几乎全用 `- [x]`，极易误读成 MaaWeb 已完成。上游事实改普通 `-`；E 节（`:43-56`）关于 `.NET Host`、`hostfxr_main` 参数污染和 `app.manifest` 的细节对无 .NET 运行时的本项目信息比极低，压成 2–3 句可借鉴要点（取舍已在下文 `:107-127` 写过）。

### D9. vendored 头 README 一处概念错误与缺同步基线
- **严重度：低｜修复风险：低**
- **位置**：`webui/include/core/asst/README.md:8-13`；引用点 `webui/src/core/core_native.cpp:3`、 `webui/include/core/asst_msg.h:3`。
- **证据**：`README:10` 写“头文件不是构建依赖”，但 `core_native.cpp` 和 `asst_msg.h` 直接 `#include` 它们并用 `decltype(&AsstXxx)` 固定函数签名。作者本意只是“构建期不链接 MaaCore 动态库”。`:8` 把个人路径 `~/Repo/...` 混入事实来源。
- **最小减法**：改为“头文件仅作编译期声明与 ABI 类型依据，构建期不链接 MaaCore 动态库”；补一行当前 vendored 基线的上游 commit 短哈希或日期。经核对，本仓 `AsstPort.h` 与本地最新上游一致，`AsstCaller.h` 仅少上游 2026-12-27 新增的 `AsstEvalOcr` 声明（不影响现有任何签名/布局，当前未使用，下次例行同步再 copy 即可，本次审查不动 vendored 头）。
