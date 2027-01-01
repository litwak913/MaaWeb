# 025 · 前端拖拽改用 dnd-kit

2027-01-02 · [D6 / D18](000-overview.md) · [架构](001-architecture.md) · [长草页对齐](011-taskqueue-parity.md)

> 待实施。先在任务队列一处验证，确认触屏、右键菜单、运行中锁定与保存一致性后，再推广到其余两处。

front 现有拖拽全部是原生 HTML5 Drag & Drop，触屏完全不可用（只能靠右键菜单上移/下移兜底），与「局域网手机控制电脑 MAA」的定位冲突。本轮把三处顺序列表换成 `@dnd-kit/svelte`，系统文件拖入保持原生。

## 现状清单

### 自研拖拽（3 处，均为原生 HTML5 DnD）

| 位置 | 场景 | 现状 |
| --- | --- | --- |
| [queue-list.svelte](../../front/src/lib/components/tasks/queue-list.svelte) | 任务队列重排 | `dragIndex` / `dropIndex` 状态机 + `<li draggable>`；按指针在行上/下半判定插入点并画指示线，拖拽项半透明；落点 `tasksSession.reorderTask`（同步 `entryStatuses`、`selectedIndex`、`#taskIdToIndex`）；整行可拖，行内含 Checkbox、按钮、右键菜单；运行中 `locked` 禁用 |
| [param-stage-field.svelte](../../front/src/lib/components/tasks/param-stage-field.svelte) | 理智作战「备选关卡」重排 | GripVertical 手柄 `draggable` + 行 `ondragover` / `ondrop`；落点 `setPlan`；仅 `use_optional_stage` 显示；另有上移/下移/删除按钮 |
| [copilot.svelte](../../front/src/routes/copilot.svelte) | 从系统拖入作业 JSON | `<svelte:window>` 级 `ondragover` / `ondrop`，只认 `dataTransfer.types.includes('Files')`；落点 `job.importFiles`；`dragging` 控制 Card 高亮 |

### 库内手势（不动）

vaul-svelte Drawer（移动端导航抽屉拖拽关闭）、bits-ui Slider（基建无人机阈值滑块）、svelte-sonner Toaster（滑动关闭）。

### 顺序相关但当前无拖拽

- [infrast-facility-field.svelte](../../front/src/lib/components/tasks/infrast-facility-field.svelte)：Rotation / Custom 房间执行顺序，仅上移/下移；[011](011-taskqueue-parity.md) 记为「拖拽排序未做（保留按钮，触屏可用）」→ 本轮纳入。
- [param-string-array-field.svelte](../../front/src/lib/components/tasks/param-string-array-field.svelte)（含 `Roguelike.blackflow_start_reward_priority`）：仅增删，但提示文案写「拖动调整顺序」→ 本轮不动，文案与实现不一致另开一条处理。
- [param-themes-field.svelte](../../front/src/lib/components/tasks/param-themes-field.svelte)、[param-recruit-tags.svelte](../../front/src/lib/components/tasks/param-recruit-tags.svelte)：仅增删。

## 决策

| # | 决策 | 结论 | 理由 |
| --- | --- | --- | --- |
| 1 | 库选型 | `@dnd-kit/svelte` 精确锁 `0.5.4`，pnpm 写入 `front/package.json` 的 `dependencies`，不上 caret | `@dnd-kit/core` 6.3.1 是 React 专用（peer `react >=16.8`），Svelte 只能用新架构包（`@dnd-kit/dom` / `state` / `abstract`）。其 peer 为 `svelte ^5.29.0`，仓库 5.61.1 满足。该包 2026-02 首发、仍在 0.x（0.6 已 beta），锁版本 |
| 2 | 范围 | 队列重排 → 备选关卡重排 → 基建房间顺序；Copilot 文件拖入保持原生 | dnd-kit 不接管系统文件拖入；先在收益最大、风险最集中的一处验证 |
| 3 | 排序语义 | 落点一次性提交：省略 `OptimisticSortingPlugin`，拖动中只画插入指示线，`onDragEnd` 才调用一次现有重排函数 | 不需要给 `tasksSession` 增加顺序快照/还原；保留现有视觉与状态语义 |
| 4 | 触发区域 | 队列保持整行可拖，PointerSensor 加 `Distance` 激活约束 | 与现状一致，不新增手柄改变操作习惯 |

### 新架构 API 要点（与网上 legacy React 教程不同，勿照抄）

- `DragDropProvider`（`@dnd-kit/svelte`）+ `createSortable`（`@dnd-kit/svelte/sortable`），元素用 `{@attach sortable.attach}` 挂载，手柄用 `attachHandle`。
- `createSortable` **必须在 provider 内部的子组件里调用**，不能 inline 在 `{#each}` 中（每次重排都会重建实例、破坏过渡动画）；`id` / `index` 用 getter 形式传入以保持响应。
- 传感器：`PointerSensor.configure({ activationConstraints: [new PointerActivationConstraints.Distance({ value })] })`；键盘为 `SortableKeyboardPlugin` / `KeyboardSensor`。
- `disabled` 支持 `true` 或 `{ draggable, droppable }` 分别禁用。
- 默认注册 `OptimisticSortingPlugin`（会直接移动 DOM 并把 drop target 设为 source 本身）；本轮按决策 3 省略，需要实时重排时才改用 `onDragOver` + `move()`（`@dnd-kit/helpers`）。

## 实施阶段

| 阶段 | 实现 | 验收 |
| --- | --- | --- |
| S1 队列重排（PoC） | 引入依赖；`<ul>` 外包 `DragDropProvider`；`<li>` 抽成 `queue-sortable-item.svelte`；`WeakMap<TaskEntry, string>` 生成稳定 id 并替换 `{#each … (index)}`；`locked` → `disabled`；落点仍调 `tasksSession.reorderTask` | 见下方「PoC 必须实测的点」全部通过 |
| S2 备选关卡重排 | 行组件化；手柄改 `attachHandle`；行 key 改本地 `rowIds`；落点 `setPlan` | 备选关卡可拖、可键盘/按钮排序；主关与 `gui.fight.stage_plan` 首项同步不变；非 `optional` 模式不出现拖拽 |
| S3 基建房间顺序 | 仅 `ordered`（Rotation / Custom）启用；`id = item.room`；把 `moveRoom(entry, room, delta)` 换成按目标下标重排或直接 `setRooms(entry, next)` | 顺序徽章、`params.facility` 投影与 `gui.infrast.rooms` 一致（满足 `storedConsistent`）；Normal 模式仍无排序控件；上移/下移保留 |
| S4 文档同步 | 更新 [011](011-taskqueue-parity.md) 中「原生 drag-drop 重排」「拖拽排序未做（保留按钮，触屏可用）」；落地后在 [000](000-overview.md) 决策表补一条前端拖拽依赖决策，并在 [003](003-backlog.md) 独立计划索引补指针 | 文档与实现一致 |

### S1 细节

- **稳定 id**：`TaskEntry` 没有 id 字段。`reorderTask` 只做 `splice` 移动、条目对象身份不变（与 `stoneOnce` 按对象身份跟随的语义一致），因此用 `WeakMap<TaskEntry, string>` 生成 id；`load()` 与复制会换新对象、重新生成 id，可接受。
- **锁定态**：`locked` 映射到 sortable 的 `disabled`，替换现有 `draggable={!locked}` + `preventDefault`。
- **落点**：只调 `tasksSession.reorderTask(from, to)`；`dirty` 是 `queue` 与保存基线的派生比较，重排后自动置脏，无需额外处理。
- **视觉**：保留现有插入指示线与拖拽项半透明；方案 B 下不使用库的位移动画。
- **i18n**：`Common.LabelSequence.Tip` 沿用；键盘/无障碍提示若新增文案，进 `front/src/lib/i18n/locales/{zh-cn,en-us}.ts` 并过 `pnpm i18n:check`（界面禁止硬编码文案）。

## PoC 必须实测的点

1. 方案 B 需要指针在目标行内的位置来判定上/下半；**拿不到就退化为「落在哪行就移到哪行下标」**。
2. 触屏：Distance 约束与列表滚动是否冲突；必要时触屏改用 `Delay` + tolerance，且不能因 `touch-action: none` 破坏列表滚动。
3. 行内 Checkbox、复制/重命名/删除、齿轮按钮点击不被拖拽吞掉；右键 `ContextMenu` 仍可用。
4. KeyboardSensor 是否与行内控件的 Space / Enter 冲突；冲突则只保留 PointerSensor（键盘重排已有右键菜单上移/下移兜底）。
5. 运行中 `locked` 不可拖；拖到列表上下边缘能自动滚动（列表在 `overflow-y-auto` 容器内）。
6. 拖拽后 `selectedIndex`、运行态条目状态、`stoneOnce`、保存与刷新后顺序一致。
7. `pnpm check`、`pnpm lint` 通过；`pnpm build` 前后体积对比；系统 WebView（WebKitGTK / WebView2）与手机浏览器实测。

## 风险

- **依赖成熟度**：0.x 新包，API 可能继续演进（0.6 已 beta）；锁版本，升级需回归三处列表。
- **体积**：`@dnd-kit/dom` 等依赖会增加产物体积，以 PoC 构建对比为准，超出可接受范围则回退到「保持原生 + 手写 pointer 事件」。
- **验证方式**：前端不立自动化测试，只能 `pnpm check` + 人工验证（含真机触屏与系统 WebView）。
- **与 Svelte keyed `{#each}` 的配合**：方案 B 省略乐观排序正是为了规避库直接移动 DOM 与 Svelte 渲染冲突的风险；若后续改实时重排，需同时补顺序快照/还原。

## 不做

- Copilot 文件拖入保持原生 HTML5 DnD（dnd-kit 不接管系统文件）。
- vaul / bits-ui / svelte-sonner 的库内手势不动。
- `string_array`、SwitchTheme 主题行序、公招标签不加拖拽。
