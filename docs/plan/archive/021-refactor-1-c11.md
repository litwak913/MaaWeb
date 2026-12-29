# 021 重构审查 · 已完成项归档（C11）

> 来源：[021 重构审查报告](../021-refactor-1.md)。完成日期：2026-12-30。

## 完成记录

提交 `b26c65c` `fix(tasks): roll back live parameter updates on rejection or save failure (C11)`。

`PUT /api/tasks`、`PUT /api/tasks/{index}/params` 和 `PUT /api/config` 共用 `LiveParamUpdates`。每次请求在 `runtime_mutex` 保护下保存原任务 ID 和含派生字段的旧参数，落盘成功后提交。core 中途拒绝或落盘失败时，按下发逆序恢复已受理项。单项恢复失败会记录日志并继续补偿，HTTP 保留原始 409 或 500 错误。任务可能已结束或拒绝恢复，补偿无法保证全部成功。详见 [001 运行中改参失败处理](../001-architecture.md)。

## 验证

- `test_tasks.cpp` 在修复前复现批量中途拒绝和三个入口写盘失败。修复后验证逆序恢复、派生字段、回滚被拒后继续、错误体、内存与磁盘配置不变，以及成功路径的 `live` / `live_indices`。
- `build` 与 `build-embed` 全量 CTest 均通过。另设置 `MAAWEB_TEST_CORE_DIR=~/maarepl` 重跑，两套 Native 安全子集均通过，已确认生成 MaaCore 日志。未连接真实设备。
- 嵌入版 Stub HTTP/WS 冒烟通过。三个入口写盘失败后，`GET /api/config` 与磁盘内容保持一致，后续 `stage_drops` 回报上次保存的 `AP-5`、`LS-5`。另验 SPA 回退、连接、启动、结构锁定、成功热更、停止、断开与关机。

---

# 原审查条目存档

### C11. 运行中热更新非原子：部分下发失败或落盘失败会留下“core 已改、配置没改”
- **严重度：中｜修复风险：中**
- **位置**：`tasks/queue_control.cpp` 的 `apply_live_task_params` / `apply_live_param_changes`；`http_api_tasks.cpp` 和 `http_api_config.cpp` 的落盘路径。
- **证据**：批量循环前 k-1 条 `set_task_params` 成功后第 k 条被拒，接口返回整体 `409` 且不写盘，但前几条在 core 里已生效；单条和批量路径在 core 下发成功后若写盘失败（500），同样留下运行态与配置漂移。C15 已补批量中途拒绝的回归测试，补偿逻辑仍待本项处理。
- **减法方案**：先决策失败语义，推荐保持 001 的“失败不落盘”，用最小补偿而非事务状态机：下发前在局部保存已成功项的旧 `live_params` 快照，后续条目失败或写盘失败时逆序回滚并记录回滚失败日志。落盘/回滚错误详情只进日志。
- **逻辑说明**：改变的是原本静默半生效的失败路径；不要把顺序简单反过来（先写盘后推 core），否则只是把不一致换到 core 拒绝场景。
