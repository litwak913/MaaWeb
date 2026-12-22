# 008 · M3 前端 · 参数表单（descriptor 驱动 + 三处特化）

> 前置：007（三栏 + 队列编辑）。基准：`GET /api/tasks/types` 描述符（MVP 8 型结构化字段表：StartUp / CloseDown / Fight / Award / Mall / Infrast / Recruit / Roguelike；其余 12 型 `fields: []`）；运行中能力元数据 `runtime_params_supported` / `runtime_editable` 为保守值，core `set_params` 返回值是最终裁决；描述符 default 仅元数据，校验后不注入 params。
> 产出：中栏 master-detail 参数表单 + 运行中热改参闭环。

- [x] **通用控件映射**（`param-form` 组件，`kind →` 控件）：`string→Input`；`int/number→` 数字输入（`min`/`max` 生效）；`bool→Switch`；`enum→Select`（`values`）；`string_array→` chips 编辑（增删标签保序，如 `buy_first`/`blacklist`/`first_tags`）；`json→` Textarea + 即时 JSON 校验（`drops`/`recruitment_time` 等走通用 JSON）。
- [x] **前端预检 + 服务端兜底**：required / 类型 / 范围 / enum 取值表单内即时标错（字段文案 + 既有 `Web.Error.TaskReason.*` reason 映射）；保存仍以 `400 invalid_task_entry{index,field,reason}` 为准；未知 params 键透传，前端不拦（对齐后端语义）。
- [x] **特化渲染器注册表**（`(type, field)` 键，未注册走通用控件，Q2-B）：
  - `Fight.stage`：关卡 Select + 「自定义」输入；清单硬编码前端（主线 / 资源收集 / 剿灭常用集），注明不随资源热更
  - `Infrast.facility`：设施勾选组 + 已选排序 chips（满足 required，免手写数组）
  - `Recruit.select` / `confirm`：星级勾选组（勾选 → 数组，满足 required，免手写 JSON）
- [x] **12 型原始 JSON 编辑器**：`fields: []` 的型（Copilot / SSSCopilot / Depot / OperBox / Custom 等）整 params 走 Textarea JSON 对象编辑 + 校验（透传未知字段）。
- [x] **运行中门控**：`running` 时 `runtime_editable=true` 字段可编辑，其余禁用 + 「下次启动生效」提示；`runtime_params_supported=false` 的型（Roguelike + 12 型）整表单禁用；保存响应 `live_indices` 命中条目 toast「已热更新生效」；`409 task_params_rejected{index,type}` toast 错误且保持 dirty（后端不落盘，本地值即重试值）。
- [x] **i18n 字段标签**：优先 `pnpm i18n:extract` 抽 WPF 对应键（Fight.Stage 等概念一致者），无对应的用 `Web.Task.Field.*`；两 locale 同步，`pnpm i18n:check` 过。

**验收**：8 型逐型手工冒烟（required 拦截、范围拦截、enum 取值、string_array 保序）；特化三处读写往返一致（stage 自定义输入、facility 勾选排序、星级勾选）；运行中改 Fight `medicine`/`times` → Stub 热更生效（`live_indices` 反馈）；对已完成条目改参 → Stub 拒绝 → `409 task_params_rejected` toast（注：按 001/002 后端对已完成条目仅落盘不调用 core，不会实际返回 409；前端 409 toast + 保持 dirty 已实现并经模拟验证）；Roguelike 运行中整表单锁定。
