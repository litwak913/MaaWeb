# 006 · M3 前端 · 会话层与最小状态页

> 前置：无（本系列第一步）。基准：后端 `daemon_app.cpp` 任务/状态端点与 `001-architecture.md:148-157` 契约；会话单例模式对齐 `lib/api/connect.svelte.ts`（模块级单例 + 构造器永久 `ws.on` 订阅 + `#` 私有字段）。
> 产出：队列会话单例 + `/` 薄壳状态页；不含编辑能力（结构编辑在 007、参数表单在 008）。

- [x] **types.ts 扩展**：`TaskTypeDescriptor`（`type` / `label_key` / `runtime_params_supported` / `fields`）与 `FieldDescriptor`（`name` / `kind` / `default` / `required?` / `values?` / `min?` / `max?` / `runtime_editable`，`kind = string|int|number|bool|enum|string_array|json`，对齐 `describe_task_types` 序列化）；`TaskEntry{type, enabled, params}`、`TasksResponse{queue}`、`PutTasksResponse{queue, live_indices}`；`ActiveTaskStatus.status` 补 `"stopped"`。
- [x] **tasks.svelte.ts 队列会话单例**：
  - `GET /api/tasks/types` 描述符拉取缓存；`GET /api/tasks` 载入队列；dirty 跟踪（结构 / enabled / params 任一变更置位）。
  - `save()` = `PUT /api/tasks`（Q10 唯一保存通道）：成功清 dirty；响应 `live_indices` 非空时 sonner「已热更新 N 项」；`409 task_structure_locked` / `400 invalid_task_entry{index,field,reason}` 走既有 `Web.Error.*` 映射 toast，并强制重拉队列对齐服务端真值；`409 task_params_rejected{index,type}` 走既有映射 toast 且保持 dirty（008 修订：本地值即重试值，不重拉）。
  - `start()`：dirty 先 `save()`（Q9，失败即中止）；再 `POST /api/start`，`202 {started:true}` 即受理，错误码 `task_running` / `not_connected` / `no_enabled_tasks` / `task_append_failed{index,type}` / `start_failed` / `core_not_ready` 全走既有文案。`stop()`：`POST /api/stop`，`202` 即受理不本地等待，`409 not_running` 按竞态处理。
  - WS 订阅 `task_chain` / `completed`：推导 `running` 翻转、当前链与链状态列表（`action` = start|completed|error|stopped|extra）；`completed` 帧存汇总（`finished_tasks`/`duration_ms`/`chains[]`）。
  - WS 回 online：`refreshStatus()` + 重拉 `GET /api/tasks`（后端连接建立不推初始帧、无重放，重连必须自拉；多客户端下队列可能已被他端改写）。
  - running 期间 3s 轮询 `GET /api/status` 填 `active_tasks` / `current_chain`（Q4），`running=false` 或 Stop 收敛即停；空闲不轮询。
- [x] **sonner Toaster 全站启用**：`App.svelte`（或 app-shell）挂 `<Toaster />`；反馈统一 `tm(apiErrorToMessage(...))`，存 `Message` 不存渲染串（本步骤起全站首次用 toast）。
- [x] **`routes/index.svelte` 薄壳**：snapshot 状态行（idle/connected/running 三态 + `current_chain`）+ Start/Stop 主按钮（接通会话）+ 队列只读列表（`label_key` 文案 + enabled）；布局暂单栏，007 重排三栏。

**验收**：`--skip-core` 下 Start（Stub 六链回放）→ `running` 翻转、`current_chain` 跟随、`completed` 汇总入会话态；重复 Start 409 toast；Stop 后 `running=false` 收敛；断 WS（杀 daemon）重连后 status / 队列自拉正确；`pnpm check` 绿。
