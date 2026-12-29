# 010 · M3 前端 · 冒烟收尾与文档同步

> M3 已关闭。以下记录区分 Stub 全流程与 Native 已验证范围。

- [x] **Stub 全流程冒烟**（`--skip-core`）：2026-12-23 通过——API/WS 脚本与无头 Chromium 页面双路验证：连接 → 编排六链（StartUp/Fight/Award/Mall/Infrast/Recruit）→ Start 日志实时滚动（含 `stage_drops`/`recruit_result` 卡与链分节）→ 运行中热改参返回 `live_indices: [1]` → Stop → 重复 Start `409 task_running` → 再 Start 无残留；页面无 console/exception 错误。
- **Native 部分验证**：MaaFw / MaaLinuxControlUnit 路径已验连接、截图、`StartUp`、`Award`、`Fight 1-7`。`MaaFwController::start_game` 为空实现，测试时手动启动游戏并使用 `start_game_enabled=false`。其余真机验证见 [002](002-mvp.md)。
- [x] **构建与检查**：2026-12-23 `pnpm check`（svelte-check 0 error / tsc / i18n 399 键×2 locale）绿；`pnpm build` 产物可挂载（vcpkg-embed 重新编译嵌入成功）；`cmake --preset vcpkg` 与 `vcpkg-embed` 双构建 ctest 全绿。后续 P1.1/P1.3（重命名/复制/删除、拖拽重排、行内操作对齐 WPF）补齐后 2026-12-24 复跑：`pnpm check` 0 error、i18n 437 键×2、`pnpm build` 绿。
- [x] **文档同步**：
  - [x] `001-architecture.md` front 模块结构：`lib/api/` 增 `tasks.svelte.ts` / `run-log.svelte.ts`，`components/tasks/` 与 `lib/tasks/`，`/` 页三栏形态与运行态同步机制一句话；`active_tasks.status` 枚举补 `stopped`；虚拟滚动条目标注 M3 已落地
  - [x] `002-mvp.md`：勾选 M3 前端条目，附实现要点与分阶段验证记录（Stub 全通过 / native 部分通过）
  - [x] `003-backlog.md` 增补：Roguelike 分队下拉（squad 取值随 theme 联动）、`Fight.stage` 关卡清单随资源热更；「日志按事件 id 回放」已有条目对齐不重复立项；截图测试/预览归属 004 C2、003 不重复立项
  - [x] 队列交互：已同步复制、重命名、删除、拖拽重排与运行中结构锁定规则。
