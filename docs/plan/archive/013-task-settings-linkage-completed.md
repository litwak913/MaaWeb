# 013 · 客户端类型、开始唤醒与设置联动完成记录

> 归档自[现行计划](../013-task-settings-linkage.md)。当前接口与配置以[架构说明](../001-architecture.md)为准。

## S1 · 单一全局客户端类型 + 派发时注入（高优先，正确性问题）— 已落地

- [x] `game.client_type` 是唯一来源；缺失或非法时只读回退到旧 `connection.client_type`，不自动迁移。`/api/connect` 忽略请求体中的 `client_type`。
- [x] daemon 侧建立单一读取口（`config::doc_client_type`）；连接/自动连接读取全局值并下发 core；客户端类型切换策略：运行中/自动连接启动中拒绝（`409 client_type_locked`），空闲已连接自动断开，下次连接/启动生效（资源按客户端分组加载的后续处理记录在 [001](../001-architecture.md)）。
- [x] 从结构化参数表单与 descriptor 移除派生字段：`StartUp.client_type`、`CloseDown.client_type`、`Fight.client_type`/`Fight.server`、`Recruit.server`；相关前端标签不再生成这些可编辑项。
- [x] 后端在构造任务参数时统一注入覆盖值（启动、自动连接启动、运行中热更新），保证即使旧配置或原始 JSON 里带旧值也不会与全局值冲突；旧值策略为「校验时忽略并清理，下次保存落盘」。
- [x] 补测试：全局客户端映射、`StartUp/Fight/Recruit/CloseDown` 参数注入、旧队列残留值不生效、自动连接取全局客户端、配置校验与读取回退。
- [x] 涉及文件面：`webui/src/tasks/task_registry.cpp`、`webui/src/config/config_store.cpp`、`webui/src/tasks/connect_request.cpp`、队列启动/热更新编排、`front/src/lib/tasks/param-schema.ts`、连接/运行设置/任务表单及 i18n；同步 [001](../001-architecture.md)。

**验收**：界面上不存在逐任务的客户端类型/服务器字段；同一时刻连接与所有任务使用同一客户端类型；修改全局客户端后重启/重连得到的参数一致；旧配置和原始 API 传入冲突值不会产生分裂状态。

## S2 · 开始唤醒表单收敛 — 已落地（2027-01-02，[026 P1.4](026-task-form-gap-audit-closed.md)）

- [x] 保持长草页不内嵌连接表单；连接未配置或失效时引导去 `/settings/connection`，Start 仍走自动连接。
- [x] 补齐 `AccountSwitchEnabled` 与 `account_name` 的联动：任务级 `gui.startup.account_switch_enabled`（缺失时按账号名非空迁移）只控制是否下发账号名，规范化时从 `params` 剥离 `AccountSwitchEnabled` / `account_switch_enabled` / `gui`；按全局连接模式/客户端类型显隐与清理。契约已同步 [001](../001-architecture.md)。
- [x] `start_game_enabled` 默认 false，PC 模式隐藏并强制置 false；前端 `app-config` 快照在设置保存/连接持久化/页面聚焦时刷新。
- [x] 账号切换手动执行只作为可选动作，不引入新的配置存储（本期不加入口，见 [026 P2.7](../026-task-form-gap-audit.md)）。

**验收**：开始唤醒面板只显示账号切换、账号名、是否启动客户端及必要说明；不再出现连接/客户端类型字段；账号切换在日服/国际服或 PC 模式下不可用。

## S3 · 已完成的配置与 ID 回写

- [x] [015-C](015-outbound-http-queue.md) 已新增可选 `third_party` 配置（企鹅物流/一图流开关与 ID），企鹅响应 ID 仅在全局值缺失或空白时写回。[001](../001-architecture.md) 记录配置与事件契约。

## S4 · 已完成的 Fight 关卡适配

- [x] `Fight` 表单和启动预检使用全局客户端的关卡目录、活动开放状态及游戏日，派生状态不写回任务 params。Native 的全球服资源重载仍见 [003](../003-backlog.md)。
