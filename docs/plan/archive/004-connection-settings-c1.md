# 004 · 连接设置页 C1 完成记录

> 归档自[现行计划](../004-connection-settings.md)。当前接口与配置以[架构说明](../001-architecture.md)为准。

| 优先级 | 功能 | 主要改动面 | 说明 |
| --- | --- | --- | --- |
| C1 | `ConnectConfig` 下拉 | 前端 + 配置 schema | 后端 `config` 已透传，成本最低、缺口最大 |
| C1 | 地址规范化 + 地址历史 | 前端 + 配置 schema | 纯字符串处理与配置持久化 |
| C1 | 高级选项 UI 与持久化 | 前端为主；两个实例选项需后端 | 重连策略先存配置，行为后续里程碑实现 |
| C1 | 触控模式修正与确认 | 前端 | 动态列表、Adb/LDPlayer 确认、说明文案 |
| C1 | 运行中锁定表单 | 前端 | 读 `status.running`，对齐 `Run.Idle` |
| C1 | adb 路径校验 | 后端轻量校验 + 前端提示 | 存在且可执行 |

## C1 · 表单与配置对齐（纯前端 + 小改）

- [x] **配置 schema 扩展**（同步 `docs/plan/001-architecture.md` 配置节）：
  `connection` 增 `config`（默认 `"General"`）、`address_history`（字符串数组，上限对齐 WPF `MaxHistoryCount`）、`retry_on_disconnected`、`allow_adb_restart`、`allow_adb_hard_restart`、`adb_lite`、`kill_adb_on_exit`。字段均缺席可容忍，保持现有未知字段透传语义。
- [x] **`ConnectConfig` 下拉**：候选与顺序对齐 WPF `ConnectSettingsUserControlModel.ConnectConfigList`；提交时带 `config`，`loadForm` 预填，成功后随连接持久化。旧值/未知值回退到 `General` 并允许重新选择。
- [x] **地址规范化**：去空格、全角冒号/分号、半角分号统一为 `:`、trim（对齐 WPF `ConnectAddress` setter）。历史记录去重并移到最前、超限淘汰；UI 提供历史下拉/列表与逐条删除。
- [x] **高级选项区**：折叠面板内放 `RetryOnDisconnected`、`AllowAdbRestart`、`AllowAdbHardRestart`、`KillAdbOnExit`、`AdbLiteEnabled` 复选框（带说明）。`RetryOnDisconnected` 默认 true、`AllowAdbRestart` 默认 true、`AllowAdbHardRestart` 默认 true、后两项默认 false。
- [x] **触控模式**：完整取值对齐 WPF `TouchMode`：`MiniTouch`（默认）/ `MaaTouch` / `Adb` / `MumuExtras` / `ModAvdExtras` / `WsaExtras`（对应 core 数值 0/1/2/4/5/6）。`MumuExtras` 仅在 MuMu extras 启用时可选（从 `extras` JSON 解析开关/路径判定），`ModAvdExtras`/`WsaExtras` 按对应 extras/平台能力显隐；切到 `Adb` 弹确认；LDPlayer + `MaaTouch` 弹确认；补齐各模式说明与降级提示。
- [x] **运行中锁定**：`status.running` 时禁用表单与提交按钮（后端 409 仍保留为兜底）。
- [x] **adb 路径校验**：提交前由后端校验路径存在且可执行（新增错误码如 `invalid_adb_path`，或独立 `POST /api/connect/validate`）；前端显示字段级错误。

**验收**：配置里保存/重载后所有新字段与下拉回填正确；地址输入 `127.0.0.1：5555；` 归一化为 `127.0.0.1:5555` 并进入历史；切触控模式触发确认；运行中控件不可编辑；非法 adb 路径给出明确错误。
