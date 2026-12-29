# 004 · 连接设置页对齐计划（对标 MaaWpfGui）

> 基准：`MaaWpfGui/Views/UserControl/Settings/ConnectSettingsUserControl.xaml` + `ConnectSettingsUserControlModel.cs`。
> 现状：`front/src/routes/settings/connection.svelte` + `front/src/lib/api/connect.svelte.ts`；`POST /api/connect` 由 [http::bind_control_api](../../webui/src/http/http_api_control.cpp) 绑定，连接参数解析与提交由 `tasks::parse_connect_request` / `submit_connect_request` 负责。
> 原则：只移植与 MaaWeb「跨平台 + Web + 远程访问」架构契合的部分；不追求全功能对齐（D1）。改动涉及配置 schema / 决策的条目先同步 [001](001-architecture.md)。
> 任务配置与设置页的边界（开始唤醒不内嵌连接表单、全局客户端类型、派生任务字段）见 `013-task-settings-linkage.md`。

## 现状差异速览

MaaWeb 目前是「显式连接的最小表单」：adb 路径 / 地址 / 触控模式 / extras JSON → 连接 → 结果与过程日志。客户端类型已按 [013](013-task-settings-linkage.md) S1 收敛为全局 `game.client_type`（运行设置页持有，连接与所有任务共用），连接表单不再保存该字段。相对 WPF 连接页主要缺：

- 连接配置 `ConnectConfig` 选择（后端已接受 `config` 字段，前端写死 `General`）
- 地址历史与地址规范化、自动探测
- 高级选项（重连策略、adb 重启、adb lite、退出杀 adb、强制替换 adb）
- 结构化模拟器 extras（现为裸 JSON 文本域）
- 截图测试 / 耗时 / 预览、窗口恢复与最小化、PC 附加窗口模式
- 触控模式动态列表、确认弹窗、tooltip 视频、表单运行中锁定
- 文件选择按钮（浏览器无法直接选本机文件）

## 优先级总表

| 优先级 | 功能 | 主要改动面 | 说明 |
| --- | --- | --- | --- |
| C1 | `ConnectConfig` 下拉 | 前端 + 配置 schema | 后端 `config` 已透传，成本最低、缺口最大 |
| C1 | 地址规范化 + 地址历史 | 前端 + 配置 schema | 纯字符串处理与配置持久化 |
| C1 | 高级选项 UI 与持久化 | 前端为主；两个实例选项需后端 | 重连策略先存配置，行为后续里程碑实现 |
| C1 | 触控模式修正与确认 | 前端 | 动态列表、Adb/LDPlayer 确认、说明文案 |
| C1 | 运行中锁定表单 | 前端 | 读 `status.running`，对齐 `Run.Idle` |
| C1 | adb 路径校验 | 后端轻量校验 + 前端提示 | 存在且可执行 |
| C2 | 截图测试（TestLink） | 后端 `/api/screenshot` + 前端 | 后端已落地（M3）：强制刷新返回 `image/png` 二进制；前端待做 |
| C2 | `AdbLiteEnabled` / `KillAdbOnExit` 下发 | 后端 `InstanceOptionKey` | core 键值 4 / 5，connect 前设置 |
| C2 | 结构化 extras 表单 | 前端序列化到现有 extras JSON | ModAVD / MuMu12 / LDPlayer / WSA / ARPS / Win32 / BlueStacks 按配置与平台展示 |
| C2 | extras 未生效提示、PC 模式警告文案 | 前端 | 配合表单 |
| C3 | 基础自动探测 | 后端探测层 + 前端候选 | 先 `adb devices` + 常见地址候选，手动确认 |
| C3 | PC / Win32 附加窗口配置 | 前端分支 + extras 通道 | 仅 Windows；窗口操作另列 |
| C3 | 重连状态机 | 后端连接管理 | RetryOnDisconnected / AllowAdbRestart / HardRestart 行为 |
| C4 | MuMuArm 检测、BlueStacks 配置、强制替换 adb、窗口恢复/最小化、触控演示视频 | 平台相关 | 按需，不承诺排期 |

## C1 · 表单与配置对齐（纯前端 + 小改）

- [ ] **配置 schema 扩展**（同步 `docs/plan/001-architecture.md` 配置节）：
  `connection` 增 `config`（默认 `"General"`）、`address_history`（字符串数组，上限对齐 WPF `MaxHistoryCount`）、`retry_on_disconnected`、`allow_adb_restart`、`allow_adb_hard_restart`、`adb_lite`、`kill_adb_on_exit`。字段均缺席可容忍，保持现有未知字段透传语义。
- [ ] **`ConnectConfig` 下拉**：候选与顺序对齐 WPF `ConnectSettingsUserControlModel.ConnectConfigList`；提交时带 `config`，`loadForm` 预填，成功后随连接持久化。旧值/未知值回退到 `General` 并允许重新选择。
- [ ] **地址规范化**：去空格、全角冒号/分号、半角分号统一为 `:`、trim（对齐 WPF `ConnectAddress` setter）。历史记录去重并移到最前、超限淘汰；UI 提供历史下拉/列表与逐条删除。
- [ ] **高级选项区**：折叠面板内放 `RetryOnDisconnected`、`AllowAdbRestart`、`AllowAdbHardRestart`、`KillAdbOnExit`、`AdbLiteEnabled` 复选框（带说明）。`RetryOnDisconnected` 默认 true、`AllowAdbRestart` 默认 true、`AllowAdbHardRestart` 默认 true、后两项默认 false。
- [ ] **触控模式**：完整取值对齐 WPF `TouchMode`：`MiniTouch`（默认）/ `MaaTouch` / `Adb` / `MumuExtras` / `ModAvdExtras` / `WsaExtras`（对应 core 数值 0/1/2/4/5/6）。`MumuExtras` 仅在 MuMu extras 启用时可选（从 `extras` JSON 解析开关/路径判定），`ModAvdExtras`/`WsaExtras` 按对应 extras/平台能力显隐；切到 `Adb` 弹确认；LDPlayer + `MaaTouch` 弹确认；补齐各模式说明与降级提示。
- [ ] **运行中锁定**：`status.running` 时禁用表单与提交按钮（后端 409 仍保留为兜底）。
- [ ] **adb 路径校验**：提交前由后端校验路径存在且可执行（新增错误码如 `invalid_adb_path`，或独立 `POST /api/connect/validate`）；前端显示字段级错误。

**验收**：配置里保存/重载后所有新字段与下拉回填正确；地址输入 `127.0.0.1：5555；` 归一化为 `127.0.0.1:5555` 并进入历史；切触控模式触发确认；运行中控件不可编辑；非法 adb 路径给出明确错误。

## C2 · 后端能力补齐

- [ ] **截图测试**：连接页增加「截图测试」按钮、耗时、结果文本和图片预览，复用 `GET /api/screenshot` 与现有 `screenshot_failed` → `Web.Error.ScreenshotFailed` 双语映射。
- [ ] **实例选项扩展**：`InstanceOptionKey` 增 `AdbLiteEnabled = 4`、`KillAdbOnExit = 5`（数值事实来源 `AsstTypes.h`），`/api/connect` 在 `async_connect` 前按配置设置 `"0"/"1"`；Stub 同步实现。注意这些是实例选项，可在连接时下发，不要求每次改配置立即调用 core。
- [ ] **结构化 extras 表单**：按所选配置/触控模式展示字段并序列化为现有 `extras` JSON 对象（连接前透传 `AsstSetConnectionExtras`；字段命名对齐 WPF `ConnectionExtra/*`）：
  - ModAVD：`root_path`
  - MuMu12：`enable`、`enable_touch`、`emulator_path`、`enable_bridge_connection`、`instance_index`
  - LDPlayer：`enable`、`emulator_path`、`manual_set_index`、`instance_index`
  - WSA：`enable`、`enable_input`、`window_name`（`Wsa.ExtrasEnabled` / `ExtrasInputEnabled` / 窗口名覆盖）
  - ARPS：`power_on_if_screen_off`、`keep_screen_on`、`exit_power_mode`（RestorePrevious 等枚举文案对齐 WPF）
  - Win32（PC 模式，仅 Windows）：`screencap_method`、`mouse_method`、`keyboard_method`、`mute_while_running`；鼠标输入中纯消息/`SendMessage` 类禁用项与迁移容错对齐 WPF `Win32Extra.OnDeserialized`
  - BlueStacks：`config_keyword`、`config_path`（按需补齐，与 C4 BlueStacks 配置一起做）
  - 保留「原始 JSON」逃生口，表单与 JSON 双向同步或二选一模式（实现时定）。
- [ ] **提示文案**：extras 已配置但当前截图/触控方式未启用时给出提醒（对齐 WPF `ExtrasNotEnabledMessage`）；PC 模式警告文案。

**验收**：Stub 下点击截图测试显示预览与耗时；真实 core 可返回截图；配置 `adb_lite`/`kill_adb_on_exit` 后连接成功且 core 行为可观测；ModAVD 表单生成的 extras 能被 core 接受。

## C3 · 探测、PC 模式与重连

- [ ] **基础自动探测**：后端探测层（`adb devices` + 常见模拟器默认地址 + 可选的进程/配置文件探测，参考 `MaaWpfGui/Helper/EmulatorHelper.cs`），前端展示候选地址供点选；不做 `AlwaysAutoDetectConnection` 强制自动连接。
- [ ] **PC / Win32 附加窗口配置**：`config == "PC"` 时隐藏 adb/地址区，展示截图/鼠标/键盘方式与运行时静音（序列化进 extras / 连接参数）；仅 Windows 生效，其他平台给出不可用提示。原 [003](003-backlog.md)「Win32 窗口连接」条目已并入本计划，[003](003-backlog.md) 不再重复。
- [ ] **重连状态机**：在 daemon 侧实现 `RetryOnDisconnected` 与 adb 重启策略（`AllowAdbRestart` / `AllowAdbHardRestart`），连接状态与事件经现有 WS 暴露；需先补 [001](001-architecture.md) 的连接生命周期说明。任务启动自动连接的最小单次尝试已随 M3.5 落地（见 [001](001-architecture.md) `/api/start`），后续在此接入重试策略。启动模拟器/PC 客户端（路径、附加命令、等待、失败重启开关）归 [018](018-global-settings-parity.md) 启动设置，连接页只负责连接参数与重连。
- [ ] **PC 连接资源差异**：PC 连接模式下客户端资源加载包含 `platform_diff/PC/resource`，外服再叠加 `platform_diff/PC/global/<client>/resource`（最新 WPF 行为，见 [013](013-task-settings-linkage.md) S4）；需与 core 资源装载/重载策略同步。
- [ ] **窗口恢复 / 最小化**：依赖 PC 模式与 core Win32 能力，仅 Windows。

**验收**：无设备时探测候选列表可用；PC 配置在 Windows 可连接附加窗口（Linux 提示不可用）；断连后按配置自动重试且状态可见。

## C4 · 按需 / 平台相关

- MuMuArm 检测并测试
- BlueStacks 配置关键字/路径
- 强制替换 adb（MaaWeb 不随附 adb，跨平台价值低）
- 触控模式演示视频（静态资源）
- 文件选择器：浏览器无法直接选本机文件；如需对齐，走 desktop 壳桥接或服务端目录浏览（后者需单独评估远程访问安全面），暂以文本输入 + 校验替代

## 决策与约束（需同步 [001](001-architecture.md)）

1. **不移植即时保存模型**：保持「提交连接 → 成功后持久化」；避免多客户端并发写配置冲突。高级选项等表单字段随连接成功一起保存。全局客户端类型另由运行设置页持有（`game.client_type`，见 [013](013-task-settings-linkage.md) S1），不属于连接表单。
2. **不移植强制自动探测；连接页保持显式连接**：连接页仍由用户显式触发；**M3.5 已单开决策并落地「开始时自动连接」**——`POST /api/start` 未连接时按已保存 `connection` 配置提交一次连接（与 `/api/connect` 共用 `connect_request`），成功后 daemon 侧 `StartCoordinator` 自动启动原队列；首版仅单次尝试 + 明确失败，不包含 `RetryOnDisconnected` / adb 重启等 C3 策略。连接页按钮、截图测试、牛牛监控仍走显式 `/api/connect`。
3. **`config` 字段解禁**：前端允许选择并持久化，`General` 不再是唯一值。
4. **extras 仍是唯一透传通道**：结构化表单只是前端到 `extras` JSON 的转换，不新增后端字段。
5. **平台能力显式降级**：PC/Win32、MuMuArm 等仅在支持的平台展示或启用。

## 与其它计划的关系

本计划覆盖连接页对齐、结构化 extras（MuMu / 雷电 / ModAVD / WSA / ARPS / Win32 / BlueStacks）、模拟器自动探测与重连策略、Win32/PC 连接；连接页之外的启动模拟器/PC 客户端路径与等待、性能/通知/全局设置见 `018-global-settings-parity.md`，任务侧 StartUp 联动见 [013](013-task-settings-linkage.md)，资源/更新见 [013](013-task-settings-linkage.md) S4 与 [020](020-update-parity.md)。[003](003-backlog.md) 不再重复列连接相关条目。
