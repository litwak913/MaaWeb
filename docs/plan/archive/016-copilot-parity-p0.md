# 016 · Copilot 单作业 P0 完成记录

> 归档自[现行计划](../016-copilot-parity.md)。当前接口与配置以[架构说明](../001-architecture.md)为准。

## P0 · M4 最小闭环

- [x] **API 契约**：`POST /api/copilot/upload` 接收 `{filename,content}`，其中 `content` 为 JSON 文本。返回 `201 {filename,stage_name,task_type}`，执行时将返回的文件名传给 `POST /api/copilot` 的 `{filename,task_type?}`。详见 [001](../001-architecture.md#copilot-单作业)。
- [x] **后端执行编排**：`Copilot`、`SSSCopilot`、`ParadoxCopilot` 单作业均通过绝对路径参数 `filename` 追加。复用 Depot 的临时任务流程、自动连接、互斥、回滚与 `POST /api/stop`。保留持久化队列中三种任务的原始 JSON 参数透传行为。
- [x] **日志与状态**：沿用 WS 生命周期事件和 `run_source:"tool"`，增加 `copilot_action`、`copilot_file_read_error`、`copilot_stage_not_supported`，Stub 可回放动作序列。
- [x] **前端页面**：支持文件选择、拖拽、快捷粘贴和手动编辑。预览关卡、类型与作业说明，点击开始时上传校验并执行。展示校验错误、执行状态、取消连接和停止操作，复用 `run-log`/`log-view` 筛选单作业日志。
- [x] **安全**：作业上限 1 MiB，原始文件名仅作校验。服务端分配独立文件名并原子写入 `<data>/copilot/`，执行前复查文件和内容。沿用 D15 鉴权。
- [x] **真机执行**（2027-01-02）：官服演习模式，`~/maarel` core v6.24.0-beta.2，MaaFw / MaaLinuxControlUnit，`os-ex-6.json`（OS-EX-6，编队已由用户准备）。上传返回 `201 {filename,stage_name:"act46side_ex06",task_type:"Copilot"}`，执行后状态为 `run_source:"tool"`、`current_chain:"Copilot"`、`active_tasks:[]`；WS 收到 `copilot_action` 顺序 `SwitchSpeed` → `Deploy`（塔露拉）→ `SkillDaemon`，`BattleProcessTask` 保存 `debug/map` 调试图未崩溃（确认 `RTLD_DEEPBIND` 修复有效），51.756 秒收到 `task_chain(completed)` 与 `completed`，游戏画面为三星「行动结束」。首次尝试记录见 [002](002-mvp-completed.md#native-补充验证)。真机手动停止未在本轮复测（Stub 已覆盖）。

**后端验证（2026-12-30）**：本地 30 份普通作业、77 份保全作业通过上传校验。Stub HTTP/WS 冒烟覆盖三类任务、动作与完成事件、重复提交、取消自动连接、停止及大小限制。Native 契约测试通过临时文件验证三类作业的 `append_task` 和 `clear_tasks`，未启动战斗。

**前端验证（2026-12-31）**：无头 Edge + 隔离 Stub 使用 OF-1、交战荒野 SSS 作业和合成的 `mem_` 样例验证导入、三类运行、动作日志、完成和停止。覆盖无效 JSON、字段路径、UTF-8 大小限制、连接失败与取消、队列草稿保留、同名队列任务与 Depot 日志隔离、断线重连、中英文及窄屏。剪贴板权限分支、文件丢失及任务追加阶段的两类错误通过浏览器模拟验证。

**验收**：粘贴一份社区 Copilot JSON 或导入文件后能通过页面启动，日志流看到 Copilot 步骤与完成/错误事件；非法 JSON/超大文件得到稳定错误码提示；Stop 立即生效；重复提交被运行状态机拒绝。
