# 007 · M3 前端 · 三栏骨架与队列编辑

> 前置：006（会话单例）。基准：WPF `TaskQueueView.xaml:45-50` 三列布局（左 ~210px 队列 + LinkStart / 中选中任务表单 / 右日志）；`PUT /api/tasks` 结构锁定语义（`same_queue_structure` 只比长度 + type/enabled，params 不比）。
> 产出：三栏布局 + 队列结构编辑（增删 / 排序 / enabled / dirty / 显式保存）；中栏参数表单占位（008 填充），右栏日志占位（009 填充）。

- [x] **三栏布局**：`lg:` 起三列 grid（左固定宽 ~280px / 中弹性滚动 / 右 ~40%），移动单列堆叠（队列 → 选中表单 → 日志）；`index.svelte` 从 006 薄壳重排。
- [x] **左栏队列列表**：条目对齐 WPF `TaskQueueView.xaml` 条目模板：最左 enabled `Checkbox`（仅切换启停，不触发选中）→ type 文案（`label_key` 直引 WPF 键，点击选中，disabled 变灰）→ 最右齿轮「任务设置」按钮（点击选中并切中栏表单）；行内悬停/聚焦区仅放复制/重命名/删除（位于齿轮左侧，触屏常驻），上移/下移收进右键 `ContextMenu` 并支持拖拽重排（对齐 WPF `TaskQueueView.xaml`），`running` 时全部禁用；选中态为 master-detail 的选择源，会话内持久防切路由丢失；「添加任务」`DropdownMenu` 对齐原版 WPF `TaskTypeList` 可加列表（Q8：StartUp / Fight / Infrast / Recruit / Mall / Award / OperProgress / Roguelike / SwitchTheme，卫戍协议等工具箱任务不列入），`fields: []` 的型带「JSON 高级」Badge；新条目 `{type, enabled: true, params: {}}`，required 字段的合法值由 008 表单内校验拦截保存。
- [x] **dirty + 显式保存**（Q3）：任一结构 / enabled / params 变更置 dirty；保存按钮唯一出口走 `tasks.save()`；可选强化：dirty 时离开路由 `beforeNavigate` 提示（非阻塞卡点）。
- [x] **运行中结构锁定**：`running` 时增删 / 排序 / enabled 控件禁用（对齐 WPF `Run.Idle` 拖拽门控），仅 params 允许变更保存；他端并发撞 `409 task_structure_locked` → Alert + 强制重拉队列。
- [x] **LinkStart/Stop 主按钮落左栏底部**（WPF 同构位置）：状态联动（idle→开始 / running→停止中）；`not_connected` 时引导跳 `/settings/connection`；`no_enabled_tasks` / `task_append_failed{index,type}` toast 已有文案。

**验收**：增删 / 排序 / enabled 保存后 `curl GET /api/tasks` 保序一致；空队列与重复 type 可保存；运行中结构控件禁用、仅改 params 的 PUT 成功返回 `live_indices` 且 toast 正确；他端（curl 直改配置）撞 409 → Alert + 重拉对齐。
