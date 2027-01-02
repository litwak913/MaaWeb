# 027 · 统一日程内核文档同步记录

> 归档自[统一日程内核](../027-schedule-kernel.md)。本次仅完成决策、契约和计划的文档同步，代码和验收仍由 [002 M5](../002-mvp.md) 跟踪。

## 5. 文档同步清单（先于代码）

| 文档 | 改动 |
| --- | --- |
| `000-overview.md` | 决策表新增 D27 / D27a–D27f（见 [027](../027-schedule-kernel.md) §0）；修改规程要求先改表再动代码 |
| `001-architecture.md` | 分层表加 `schedule/`；REST 表加 `GET /api/schedule/preview`；状态与启停补 `decisions`；任务级 GUI 状态补 `gui.infrast` / `gui.mall` / `gui.award` 契约；事件流补 Award kind 与记录写回；配置 schema 补字段并写明「records 由 daemon 独占写」与「`version` 不 bump」；写明 Infrast 同一任务两套时间基是有意为之 |
| `023-resource-data-api-parity.md` | **推翻**「daemon 不实现 `-1`、由前端解析」：改为 daemon 按本机墙钟解析 `gui.infrast.plan_auto`；`params.plan_index` 仅在 `plan_auto` 缺省时生效；`start > end` 校验报错 |
| `011-taskqueue-parity.md` | P2.5 指向 027，P3.2 标注「复用 027 内核，触发器后置」；P2.2 标明周排班与时段解析由日程内核负责（待实施）；P2.4 Award 修正「core 只读 6 键」 |
| `026-task-form-gap-audit.md` | P1.1 / P1.2 / P1.6 标记「由 027 覆盖」；P1.2 的「取舍说明」改为「已重开 023 契约」 |
| `002-mvp.md` | 新增里程碑（如 M5 · 日程内核）P0 / P1 / P2 条目与验收标准 |
| `003-backlog.md` | 无需改动（定时器仍在 011 P3.2） |

**同步状态（2027-01-02）：上表六项已全部落地**（000 决策表 D27 / D27a–D27f；001 分层、REST 表、状态与启停、任务级 GUI 状态、事件流、基建方案联动、配置 schema 与新增「日程内核、决策协议与执行记录」小节；023 契约重开；011 P2.2 / P2.4 / P2.5 / P3.2；026 覆盖说明与 P1.1 / P1.2 / P1.6 处置；002 M5.0–M5.2 里程碑）。
