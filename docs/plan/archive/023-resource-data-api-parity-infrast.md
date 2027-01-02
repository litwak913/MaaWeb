# 023 · 基建方案目录、详情与导入完成记录

> 归档自[资源与数据接口（二）](../023-resource-data-api-parity.md)。接口契约见 [001](../001-architecture.md#基建方案目录与导入)。[M5.1](../002-mvp.md) 已将方案时段解析迁至 daemon，规则见[日程内核](../027-schedule-kernel.md)。

## P1 · 基建方案目录与导入

> 状态（2027-01-02）：本节三接口与任务参数联动已在 daemon 落地，契约见 [001 基建方案目录与导入](../001-architecture.md#基建方案目录与导入)，doctest 见 `webui/tests/test_infrast_plans.cpp`，Stub HTTP 冒烟见 `test_http_server.cpp` 与 `test_start_coordinator.cpp`。落地时的取舍：存在性校验覆盖全部队列写入口（`PUT /api/tasks`、`PUT /api/tasks/{index}/params`、`PUT /api/config`）与启动预检；`plan_index` 严格校验 `0 ≤ plan_index < plan_count`；受控目录内的旧绝对路径在保存时改写为逻辑 ID，追加与热更新时两种形式都能解析。导入原始上传名旁存于 `<data_dir>/infrast/.meta/` 供列表与详情展示，缺失时回退生成名；前端 `Infrast.mode` 常量已修正为 `10000 = Custom` / `20000 = Rotation` 并登记错误码文案。前端方案下拉、导入入口与按 `period` 自动选择已于 2027-01-02 落地，见 [011 P2.2](011-taskqueue-parity-completed.md#p22-infrast-基建换班)。

WPF 的 `InfrastTaskUserControlModel` 从 `resource/custom_infrast/` 读取内置 JSON，也允许通过文件选择器使用任意本地 JSON。Web 客户端无法读取 daemon 主机的文件选择结果，因此必须提供受控的服务端目录和导入路径。不能把绝对路径直接暴露给远程浏览器，也不能允许通过任务参数读取任意文件。

### `GET /api/resources/infrast-plans`

返回内置方案和用户导入方案的摘要。

```json
{
  "available": true,
  "resource_dir": true,
  "plans": [
    {
      "id": "builtin/153_layout_3_times_a_day.json",
      "name": "153 三班",
      "source": "builtin",
      "filename": "153_layout_3_times_a_day.json",
      "title": "153",
      "description": null,
      "plan_count": 3,
      "plans": [
        {
          "index": 0,
          "name": "默认",
          "description": null,
          "description_post": null,
          "period": []
        }
      ]
    }
  ]
}
```

接口约定如下。

- `id` 是 daemon 分配的逻辑 ID，不是操作系统路径。
- `source` 使用 `builtin` 或 `imported`。内置文件来自 `resource/custom_infrast/`，导入文件来自 `<data_dir>/infrast/`。
- `plans` 只返回 WPF 方案选择器需要的 `index`、名称、描述和时间段。时间段统一为 `HH:mm` 字符串数组。
- 目录缺失或文件损坏时返回 200、`available:false` 或部分可用列表，并把细节写入 daemon 日志。
- 读取时必须限制文件大小、JSON 深度、计划数量和每个时间段的数量。时间段必须是合法的 `HH:mm`，不接受路径穿越和符号链接逃逸。

### `GET /api/resources/infrast-plans/{id}`

返回已验证的完整 `CustomInfrastConfig`，用于编辑器回显和诊断。只接受接口返回的逻辑 ID。未知 ID、内置文件缺失和导入文件缺失统一返回 `404 not_found`。

### `POST /api/resources/infrast-plans`

接收 JSON 对象 `{ "filename": "...", "content": "..." }`，语义对齐已落地的 `POST /api/copilot/upload`。

- `filename` 只用于展示和扩展名校验，不参与路径拼接。
- `content` 是 UTF-8 JSON 文本，服务端验证 `title`、`description`、`plans`、`period` 的类型和上限。
- 服务端生成独立逻辑 ID，原子写入 `<data_dir>/infrast/`，成功返回 `201` 和完整摘要。
- 非法 JSON、超限、时间段非法、计划为空分别返回稳定错误码。建议使用 `invalid_json`、`infrast_plan_too_large`、`invalid_infrast_plan`、`infrast_plan_write_failed`。
- 导入文件不得覆盖内置文件。是否允许删除导入方案由后续 UI 需求决定，首版不提供删除接口，避免任务仍引用文件时产生悬空路径。

### 任务参数联动

`Infrast.filename` 不再直接要求前端填写绝对路径。建议保存逻辑 ID 或受控相对名，daemon 在追加任务前解析为绝对路径并再次校验。`plan_index` 继续保存整数，服务端在 `PUT /api/tasks` 和启动预检阶段检查其是否存在。旧配置中的绝对路径只允许在受控目录内迁移，目录外路径返回明确校验错误。

`plan_index` 的时间轮换语义按 [027](../027-schedule-kernel.md) 重开（[000](../000-overview.md) D27）：`gui.infrast.plan_auto` 为真时由 daemon 按本机墙钟解析 `period`，此时 `params.plan_index` 不生效；`plan_auto` 缺省时仍按 `0 ≤ plan_index < plan_count` 严格校验。本节只提供方案目录、详情与导入接口，不实现时段解析。

验收要求如下。

- 内置方案列表与 WPF 当前五个内置预设文件一致，同时允许资源包新增文件出现在列表中。
- 导入后可回读标题、计划数量、时间段和计划索引。
- 任务保存、复制、运行和重启后均不丢失逻辑 ID。
- 绝对路径、`..`、符号链接、超大文件和坏 JSON 均无法越过受控目录。
- Stub doctest 覆盖目录枚举、导入校验、时间段解析、旧路径迁移和并发读取。

## 文档同步与测试

- [x] 将本文件加入 `docs/plan/003-backlog.md` 的独立计划索引。
- [x] 在 [011](../011-taskqueue-parity.md) P2.0 的资源接口条目中改为链接本文件，并保留已落地接口清单。
- [x] 在 [017](../017-toolbox-parity.md) 中把 `GET /api/resources/minigames` 的契约引用改为本文件。

已同步 [001](../001-architecture.md) 的基建方案接口。纯解析/枚举/导入/迁移/并发 doctest、`bind_resources_api` 钩子冒烟、路由与 413 冒烟、任务参数联动冒烟，以及 `MAAWEB_TEST_CORE_DIR` 下的真实 core 枚举与追加。
