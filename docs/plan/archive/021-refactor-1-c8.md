# 021 重构审查 · 已完成项归档（C8）

> 来源：[021 重构审查报告](../021-refactor-1.md)。完成日期：2026-12-29。

## 完成记录

提交 `b5ed52c` `fix(tasks): validate JSON parameter containers against field defaults (C8)`。

`validate_task_params` 按字段默认值校验 `json` 的外层数组或对象类型，保留 `kind: "json"`、容器内容和未知字段透传行为。枚举校验并入同一 `switch`，非法枚举仍返回 `invalid_field`。

- 回归测试：修复前 `Recruit.select: null`、`Recruit.confirm: "x"`、`Roguelike.core_char_list: {}` 和 `Fight.drops: []` 均被放行；修复后均返回对应字段的 `invalid_type`，合法 `drops` 对象原样保留。
- `build` 与 `build-embed` 全量 `ctest` 通过。未设置 `MAAWEB_TEST_CORE_DIR`，Native 子集未启用。
- Stub HTTP 冒烟：7 个字段的合法默认值均能保存。分别传入 `null`、字符串及错误容器类型，覆盖 `PUT /api/tasks`、`PUT /api/tasks/{index}/params` 和 `PUT /api/config`；63 次请求均返回 `400 invalid_task_entry`，字段路径、下标和 `invalid_type` 正确，队列与配置未变。

---

# 原审查条目存档

### C8. `FieldKind::Json` 对声明字段写死 `type_ok = true`，必填数组可被 `null` 绕过
- **严重度：中｜修复风险：低**
- **位置**：`webui/src/tasks/task_registry.cpp:152-153`、`:277-330`。
- **证据**：`Recruit.select/confirm` 标了 `required=true` 且默认值为数组，但 `FieldKind::Json` 分支不校验类型，因此 `select:null`、`confirm:"x"` 能通过 400 前校验，直到 `append_task` 才变成 `502` 或热更 `409`。同类还有 `Fight.drops` 等共 7 个字段。
- **减法方案**：保持 wire 上的 `"kind":"json"` 不变，按现有 `field.default_value` 容器类型校验 `value.is_array()` 或 `value.is_object()`，无需新增字段 schema。顺手把上方单独处理的 Enum 并入 switch，删除不可达的 `case Enum` 和恒初值 `type_ok`。
