# 010 · M3 前端 · 冒烟收尾与文档同步

> 前置：006–009 全部完成。产出：M3 整体验收 + 文档一致性收口。

- [ ] **Stub 全流程冒烟**（`--skip-core`）：连接 → 编排六链 → Start 日志实时滚动 → 运行中热改参（live 反馈）→ Stop → 重复 Start 409 → 再 Start 无残留。
- [ ] **native 全流程冒烟**（`--core-dir ~/maarepl`，MaaFw / MaaLinuxControlUnit 连接路径）：002 M3 验收口径编排 `StartUp → Fight(剿灭/指定关卡) → Award → Mall → Infrast → Recruit` 全程；Stop 立即生效；daemon 反复启停无状态残留。
- [ ] **构建与检查**：`pnpm check`（svelte-check + tsc + i18n:check）绿；`pnpm build` 产物可挂载；`cmake --preset vcpkg` 与 `vcpkg-embed` 双构建 ctest 全绿。
- [ ] **文档同步**：
  - `001-architecture.md` front 模块结构：`lib/api/` 增 `tasks.svelte.ts` / `run-log.svelte.ts`，`components/tasks/`，`/` 页三栏形态与运行态同步机制一句话
  - `002-mvp.md`：勾选 M3 前端条目，附实现要点（对齐已勾选条目体例）
  - `003-backlog.md` 增补：Roguelike 分队下拉（squad 取值随 theme 联动）、`Fight.stage` 关卡清单随资源热更；「日志按事件 id 回放」已有条目对齐即可，不重复立项；截图预览确认归属 004 C2、003 不重复立项

**验收**：002 M3 里程碑整段可勾选关闭；`docs/plan/` 与代码现状一致。
