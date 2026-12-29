# 021 重构审查 · 已完成项归档（C12）

> 来源：[021 重构审查报告](../021-refactor-1.md)。完成日期：2026-12-30。

## 完成记录

提交 `430b9dc` `fix(webui): normalize manual and automatic connection fields together (C12)`。

`POST /api/connect` 和未连接时的 `POST /api/start` 共用 `parse_connect_request`。四个字符串字段去除首尾空白，必填项不能为空，可选项为空时用默认值。`extras` 缺席、`null` 或 `{}` 均跳过下发，提交层移除了重复的对象检查。客户端类型仍从配置读取。

非字符串 `touch_mode` 和 `config` 在手动连接时分别返回 `400 invalid_touch_mode`、`400 invalid_config`，前端已同步中英文提示。自动连接遇到无效配置仍返回 `409 connection_not_configured`。详见 [001 连接参数规则](../001-architecture.md)。

## 验证

- `test_start_coordinator.cpp` 在修复前复现空白必填项和非字符串可选项被受理。修复后验证两条入口的字段校验、默认值、HTTP 错误码及 `extras` 跳过和按触控模式下发。
- `build` 和 `build-embed` 的默认全量 CTest 均通过。设置 `MAAWEB_TEST_CORE_DIR=~/maarepl` 后两套全量测试也均通过，确认 Native 安全子集实际运行并生成独立的 MaaCore 日志。未连接真实设备。
- 嵌入版 Stub HTTP/WS 冒烟通过：手动连接和自动连接的 `connection` 帧回传相同的规范化参数，`async_call` 按 `call_id` 对应。另验非法输入、SPA 回退、启动期间拒绝重连、运行中改参、停止、断开和关机。
- `pnpm check` 和 `pnpm build` 通过；保留 TypeScript `baseUrl` 弃用和 Vite 产物体积警告。

---

# 原审查条目存档

### C12. `/api/connect` 与自动连接各写一套字段解析，同一参数两种结果
- **严重度：中｜修复风险：中**
- **位置**：`webui/src/http/http_api_control.cpp:95-137`；`webui/src/tasks/connect_request.cpp:14-40`、`:44-111`；`webui/include/tasks/connect_request.h:23`。
- **证据**：
  - HTTP 不 trim `adb_path/address`（纯空格地址实测返回 202）；配置路径 trim 并拒绝空白。
  - `touch_mode`/`config` 非字符串在 HTTP 被静默当缺省（实测 202），字符串非法值却 400。
  - `"extras":null` 在 HTTP 被赋给 `optional<json>` 后判为非对象报 400，配置路径却忽略 null；空对象 `{}` 在 HTTP 会调 `set_connection_extras`，配置路径却跳过。
  - `submit_connect_request` 内 `!extras->is_object()` 与 Adapter 层已有的对象校验重复。
- **减法方案**：删除 `submit_connect_request` 中重复的 `is_object()`；提取一个 JSON→`ConnectRequest` 的共用字段归一化函数，两条入口共用 trim/默认值/extras 规则，HTTP 只映射自身错误码。
- **逻辑说明**：统一后非法/边界请求的响应会变化（属修正不一致）。实施前确认两点口径并同步 001：① `extras:null` 按缺席还是 400（建议缺席，`{}` 也不调用 extras）；② 非字符串 `touch_mode/config` 是否严格 400（建议 400）。
