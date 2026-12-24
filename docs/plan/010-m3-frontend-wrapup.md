# 010 · M3 前端 · 冒烟收尾与文档同步

> 前置：006–009 全部完成。产出：M3 整体验收 + 文档一致性收口。

- [x] **Stub 全流程冒烟**（`--skip-core`）：2026-12-23 通过——API/WS 脚本与无头 Chromium 页面双路验证：连接 → 编排六链（StartUp/Fight/Award/Mall/Infrast/Recruit）→ Start 日志实时滚动（含 `stage_drops`/`recruit_result` 卡与链分节）→ 运行中热改参返回 `live_indices: [1]` → Stop → 重复 Start `409 task_running` → 再 Start 无残留；页面无 console/exception 错误。
- [ ] **native 全流程冒烟**（`--core-dir ~/maarepl`，MaaFw / MaaLinuxControlUnit 连接路径）：**进行中**——连接成功（`wlr_socket_path=/run/user/1000/wayland-1`，1280×720，截图 PNG 正常）；`StartUp`（`client_type=Official`、`start_game_enabled=false`，游戏已手动启动）约 30.5s 完成；`Award`（award+mail）约 9.2s 完成；`Fight` 指定关卡 `1-7` `times=1` 约 109.3s 完成（理智 148→142，三星 `stage_drops` 含固源岩/龙门币/声望/基础作战记录；`core_event ExceededLimit` 与 `subtask_error LastBattleStageName` 为可选前次作战分支回退，非失败）。待验：`Mall` / `Infrast` / `Recruit` 六链全程、Stop 立即生效、daemon 反复启停无状态残留。备注：`MaaFwController::start_game` 为空实现，`StartUp.start_game_enabled=true` 会报 `start_game_failed`，native 冒烟使用默认 `false`。
- [x] **构建与检查**：2026-12-23 `pnpm check`（svelte-check 0 error / tsc / i18n 399 键×2 locale）绿；`pnpm build` 产物可挂载（vcpkg-embed 重新编译嵌入成功）；`cmake --preset vcpkg` 与 `vcpkg-embed` 双构建 ctest 全绿。后续 P1.1/P1.3（重命名/复制/删除、拖拽重排、行内操作对齐 WPF）补齐后 2026-12-24 复跑：`pnpm check` 0 error、i18n 437 键×2、`pnpm build` 绿。
- [x] **文档同步**：
  - [x] `001-architecture.md` front 模块结构：`lib/api/` 增 `tasks.svelte.ts` / `run-log.svelte.ts`，`components/tasks/` 与 `lib/tasks/`，`/` 页三栏形态与运行态同步机制一句话；`active_tasks.status` 枚举补 `stopped`；虚拟滚动条目标注 M3 已落地
  - [x] `002-mvp.md`：勾选 M3 前端条目，附实现要点与分阶段验证记录（Stub 全通过 / native 部分通过）
  - [x] `003-backlog.md` 增补：Roguelike 分队下拉（squad 取值随 theme 联动）、`Fight.stage` 关卡清单随资源热更；「日志按事件 id 回放」已有条目对齐不重复立项；截图测试/预览归属 004 C2、003 不重复立项
  - [x] `007` / `011` 同步 P1.1/P1.3 队列交互落地：行内操作对齐 WPF（仅复制/重命名/删除，上移下移收进右键菜单）、拖拽重排与落点指示、`tasksSession.reorderTask`（运行中锁定）；`001` front 模块与长草页概述、`002` M3 实现要点同步条目 `name` 与最新检查结果

**验收**：002 M3 里程碑整段可勾选关闭；`docs/plan/` 与代码现状一致。
